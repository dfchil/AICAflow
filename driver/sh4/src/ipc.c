#include <aicaflow/firmware.h>
#include "host_internal.h"

uint32_t g_dynamic_base, g_asset_limit;
afx_block_t *g_free_blocks, *g_allocs;
uint32_t g_free_count, g_free_capacity, g_alloc_count, g_alloc_capacity;
afx_asset_slot_t *g_assets;
uint32_t g_asset_capacity;
afx_flow_banks_t *g_flow_banks;
uint32_t g_flow_bank_count, g_flow_bank_capacity;
afx_instance_slot_t g_instances[AFX_MAX_FLOW_SLOTS];
uint64_t g_available_channels = UINT64_MAX;
uint64_t g_live_slots, g_recycles_held;
uint64_t g_map_used[AFX_CHANNEL_MAP_ARENAS];
bool g_dsp_scene;
uint32_t g_dsp_ring, g_dsp_ring_bytes;
bool g_dsp_ring_placed;
uint16_t g_dsp_return_left, g_dsp_return_right;
uint32_t g_next_sequence = 1;
uint32_t g_queue_head; /* Only the SH-4 advances head, so it need not be read back. */
uint32_t g_queue_tail_seen; /* The last tail read back; see enqueue(). */
uint32_t g_endings_held;
bool g_ready, g_lifecycle;
volatile bool g_upload_dma_done;
afx_asset_t g_upload_dma_asset;
uint32_t g_upload_dma_bytes, g_upload_dma_offset;
bool g_upload_dma_stream;
mutex_t g_host_mutex = RECURSIVE_MUTEX_INITIALIZER;
uint32_t const g_spu_base = AFX_SPU_RAM_BASE_SH4;

/* The AICA's main-CPU interrupt (see AFX_AICA_MCIPD) runs a KOS threaded
 * handler: in interrupt context only the ASIC event is masked; a KOS worker
 * thread then clears the interrupt, drains the event ring, takes each reported
 * slot's observation, recycles instances that ended and reports them, and
 * unmasks. The program makes no call for any of it. KOS calls the masking
 * part again for every other ASIC interrupt while the line is raised; that
 * only masks again and wakes the worker, which coalesces. KOS hooks
 * ASIC_EVT_SPU_IRQ nowhere itself; a program that does must not use AICAflow. */
#define AICA_REG_SH4(offset) (0xa0700000u + (offset))
static volatile bool g_host_irq_seen;
volatile bool g_host_long_hold;
static uint32_t g_event_tail, g_event_overflows;
static void host_irq_mask(uint16_t code) {
    asic_evt_disable(code, ASIC_IRQ_DEFAULT);
    g_host_irq_seen = true;
}
static void host_irq_unmask(uint16_t code) {
    asic_evt_enable(code, ASIC_IRQ_DEFAULT);
}
/* Slots with news since the last call, from the event ring; every slot after
 * an overflow. The caller holds g2_lock_scoped(). */
static uint64_t events_take(void) {
    uint32_t head = read_spu_word_raw(AFX_QUEUE_ADDR + offsetof(afx_cmd_queue_t, event_head));
    uint32_t overflows = read_spu_word_raw(AFX_QUEUE_ADDR + offsetof(afx_cmd_queue_t, event_overflows));
    uint64_t changed = 0;
    if (overflows != g_event_overflows || head - g_event_tail > AFX_EVENT_CAPACITY) {
        g_event_overflows = overflows;
        changed = UINT64_MAX;
    } else {
        /* Only the words that hold the new events are read: for most
         * interrupts, one. */
        uint32_t word = 0, loaded = UINT32_MAX;
        for (uint32_t at = g_event_tail; at != head; ++at) {
            uint32_t slot = at & (AFX_EVENT_CAPACITY - 1u);
            if (slot / 4u != loaded) {
                loaded = slot / 4u;
                word = read_spu_word_raw(AFX_QUEUE_ADDR + offsetof(afx_cmd_queue_t, events) + loaded * 4u);
            }
            uint32_t index = (word >> ((slot & 3u) * 8u)) & 0xffu;
            if (index < AFX_MAX_FLOW_SLOTS) changed |= UINT64_C(1) << index;
        }
    }
    if (head != g_event_tail) {
        g_event_tail = head;
        g2_write_32_raw(g_spu_base + AFX_QUEUE_ADDR + offsetof(afx_cmd_queue_t, event_tail), head);
    }
    return changed;
}
static void host_events(uint32_t code, void *data) {
    (void)code; (void)data;
    /* Blocking: an upload may hold the lock for a while, and this thread can
     * wait it out where the program's calls cannot. */
    mutex_lock(&g_host_mutex);
    /* Clear before reading, and read the register back so the clear has landed:
     * news published before it is then visible to the reads that follow, and
     * news published after it raises the interrupt again. One bus lock covers
     * the clear and the ring. */
    bool live = g_ready && g_lifecycle;
    uint64_t changed = 0;
    {
        g2_lock_scoped();
        g2_write_32_raw(AICA_REG_SH4(AFX_AICA_MCIRE), AFX_AICA_MCI_SCPU);
        g2_fifo_wait();
        (void)g2_read_32_raw(AICA_REG_SH4(AFX_AICA_MCIPD));
        if (live) changed = events_take();
    }
    if (live) {
        /* The live slots with news, and those whose RECYCLE a full ring held
         * back, in slot order; no other slot is looked at. */
        for (uint64_t slots = (changed | g_recycles_held) & g_live_slots; slots; slots &= slots - 1u)
            (void)update_slot(afx_lowest_slot(slots));
        if (g_endings_held) endings_send();
    }
    mutex_unlock(&g_host_mutex);
    events_report_ended();
}
static void host_irq_stop(void) {
    asic_evt_disable(ASIC_EVT_SPU_IRQ, ASIC_IRQ_DEFAULT);
    asic_evt_remove_handler(ASIC_EVT_SPU_IRQ); /* Also ends the worker thread. */
    g2_write_32(AICA_REG_SH4(AFX_AICA_MCIEB), 0);
    g2_write_32(AICA_REG_SH4(AFX_AICA_MCIRE), AFX_AICA_MCI_SCPU);
    g_host_irq_seen = false;
}
/* The firmware raises the interrupt once after booting: unmask, and wait for
 * it to arrive. */
static bool host_irq_start(void) {
    g_host_irq_seen = false;
    g_event_tail = g_event_overflows = 0;
    if (asic_evt_request_threaded_handler(ASIC_EVT_SPU_IRQ, host_events, NULL,
                                          host_irq_mask, host_irq_unmask)) return false;
    g2_write_32(AICA_REG_SH4(AFX_AICA_MCIEB), AFX_AICA_MCI_SCPU);
    asic_evt_enable(ASIC_EVT_SPU_IRQ, ASIC_IRQ_DEFAULT);
    uint64_t started = timer_ms_gettime64();
    while (!g_host_irq_seen && timer_ms_gettime64() - started < 100) thd_pass();
    if (!g_host_irq_seen) host_irq_stop();
    return g_host_irq_seen;
}
uint32_t new_sequence(void) {
    if (!g_next_sequence) ++g_next_sequence;
    return g_next_sequence++;
}
int enqueue(uint32_t opcode, uint32_t reference, uint32_t sequence,
            uint32_t flags, const void *payload, uint32_t payload_size) {
    /* A STOP or PAUSE that found the ring full was asked for before this. */
    if (g_endings_held) endings_send();
    return queue_command(opcode, reference, sequence, flags, payload, payload_size);
}
bool queue_has_room(uint32_t commands) {
    if (commands > AFX_CMD_QUEUE_CAPACITY) return false;
    g2_lock_scoped();
    if (g_queue_head - g_queue_tail_seen > AFX_CMD_QUEUE_CAPACITY - commands)
        g_queue_tail_seen = g2_read_32_raw(g_spu_base + AFX_QUEUE_ADDR + offsetof(afx_cmd_queue_t, tail));
    return g_queue_head - g_queue_tail_seen <= AFX_CMD_QUEUE_CAPACITY - commands;
}
/* One command into the ring, by a caller holding g2_lock_scoped(). */
int queue_command_locked(uint32_t opcode, uint32_t reference, uint32_t sequence,
                         uint32_t flags, const void *payload, uint32_t payload_size) {
    if (!g_ready || !g_lifecycle || payload_size > AFX_CMD_PAYLOAD_BYTES) return -AFX_UNSUPPORTED;
    if (opcode > AFX_CMD_OPCODE_MAX || flags > AFX_CMD_FLAGS_MAX || !AFX_CMD_REFERENCE_OK(reference))
        return -AFX_BAD_COMMAND;
    uint32_t head = g_queue_head;
    /* Only the ARM7 advances tail, so the last value read is a lower bound on
     * it: room seen then is still there. Tail is read back over G2 only when
     * that view has no room, once per AFX_CMD_QUEUE_CAPACITY commands at most. */
    if (head - g_queue_tail_seen >= AFX_CMD_QUEUE_CAPACITY)
        g_queue_tail_seen = g2_read_32_raw(g_spu_base + AFX_QUEUE_ADDR + offsetof(afx_cmd_queue_t, tail));
    uint32_t tail = g_queue_tail_seen;
    if (head - tail > AFX_CMD_QUEUE_CAPACITY) return -AFX_BAD_FIRMWARE;
    if (head - tail == AFX_CMD_QUEUE_CAPACITY) return -AFX_IPC_FULL;
    afx_cmd_t command __attribute__((aligned(32))) = {
        .word = AFX_CMD_WORD(opcode, flags, reference), .sequence = sequence };
    if (payload_size) memcpy(command.payload, payload, payload_size);
    uint32_t address = g_spu_base + AFX_QUEUE_ADDR + offsetof(afx_cmd_queue_t, commands) +
                       (head & (AFX_CMD_QUEUE_CAPACITY - 1u)) * sizeof(command);
    const uint32_t *words = (const uint32_t *)&command;
    /* The AICA sees the command only after the G2 FIFO has drained: the
     * command's words, then the head, as KOS's sound command queue does. Only
     * the words the command has are written, eight at most, which is what
     * the FIFO holds: the time goes to the FIFO's draining, half a
     * microsecond a word. */
    g2_fifo_wait();
    for (uint32_t i = 0; i < AFX_CMD_WORDS(payload_size); ++i) g2_write_32_raw(address + i * 4, words[i]);
    g2_fifo_wait();
    g2_write_32_raw(g_spu_base + AFX_QUEUE_ADDR + offsetof(afx_cmd_queue_t, head), head + 1u);
    g_queue_head = head + 1u;
    return AFX_OK;
}
int queue_command(uint32_t opcode, uint32_t reference, uint32_t sequence,
                  uint32_t flags, const void *payload, uint32_t payload_size) {
    if (!g_ready || !g_lifecycle) return -AFX_UNSUPPORTED;
    g2_lock_scoped();
    return queue_command_locked(opcode, reference, sequence, flags, payload, payload_size);
}
bool read_observed(uint32_t index, uint32_t *last_epoch, afx_instance_status_t *out, bool whole) {
    if (index >= AFX_MAX_FLOW_SLOTS || !last_epoch || !out) return false;
    uint32_t base = AFX_OBSERVED_ADDR + index * sizeof(afx_observed_t);
    /* One bus lock for the record and its epoch read twice. */
    g2_lock_scoped();
    uint32_t first = read_spu_word_raw(base);
    if ((first & 1u) || first == *last_epoch) return false;
    uint32_t state = read_spu_word_raw(base + 8);
    afx_instance_status_t copy = {
        .reference = read_spu_word_raw(base + 4), .state = state & AFX_STATE_MASK,
        .sequence = read_spu_word_raw(base + 12), .result = read_spu_word_raw(base + 16),
        .position = out->position, .next_deadline = out->next_deadline,
        .detail = out->detail, .loops = state >> AFX_STATE_LOOPS_SHIFT
    };
    /* A free record, and one that runs or is parked as it was, is taken
     * without its position, deadline and detail: no one is told them, and
     * afx_instance_refresh() reads them on request. A loop, a pause, an end
     * and a refused command report them. */
    bool as_it_was = (copy.state == AFX_RUNNING || copy.state == AFX_PARKED) &&
                     copy.result == AFX_OK && copy.loops == out->loops;
    if (whole || (copy.state != AFX_FREE && !as_it_was)) {
        copy.position = read_spu_word_raw(base + 20);
        copy.next_deadline = read_spu_word_raw(base + 24);
        copy.detail = read_spu_word_raw(base + 28);
    }
    if (first != read_spu_word_raw(base) || (first & 1u)) return false;
    *out = copy;
    *last_epoch = first;
    return true;
}
/* Leaves the sound chip silent and the DSP stopped, at afx_init() whatever
 * the program before left, and at afx_shutdown() for the program after: KOS's
 * spu_init() at its start turns the master volume up and clears the sound RAM
 * but leaves the DSP running. A DSP left on, its outputs open and DC in EFREG
 * (seen: 0x0f1f/0x0f0f and 0x7fef after a program that quit without
 * afx_shutdown()), was a bang there, and noise while its ring was cleared. */
static void stop_driver(void) {
    host_irq_stop();
    /* Every DSP output off first, before spu_disable() turns the master
     * volume up. The CD inputs (EXTS) stay as set. */
    for (uint32_t output = 0; output < 16; ++output)
        g2_write_32(0xa0702000u + output * 4u, 0);
    spu_disable();
    /* ARM reset does not stop DSP. Remove memory accesses and drain the DSP
     * pipeline before its former ring can become firmware or asset memory. */
    for (uint32_t step = 0; step < 128; ++step)
        g2_write_32(0xa0703408u + step * 16u, 2);
    thd_sleep(2);
    /* Then nothing of the program stays, as the firmware's dsp_disable()
     * leaves it: coefficients, addresses and program, TEMP, MEMS, EFREG, and
     * the ring at 0. */
    for (uint32_t word = 0; word < 0x300u; ++word) g2_write_32(0xa0703000u + word * 4u, 0);
    for (uint32_t word = 0; word < 256u; ++word) g2_write_32(0xa0704000u + word * 4u, 0);
    for (uint32_t word = 0; word < 64u; ++word) g2_write_32(0xa0704400u + word * 4u, 0);
    for (uint32_t word = 0; word < 16u; ++word) g2_write_32(0xa0704580u + word * 4u, 0);
    g2_write_32(0xa0702804u, 0);
}
int afx_init(const void *firmware, uint32_t size) {
    afx_firmware_info_t info;
    afx_result_t valid = afx_firmware_validate(firmware, size, &info);
    if (valid) return -(int)valid; /* No reset on rejected image. */
    g_ready = g_lifecycle = false;
    stop_driver();
    /* Assets are uploaded before use and a DSP ring is filled when its scene
     * is programmed. Only the control region needs a known state: a stale
     * status block must not look like a booted driver. */
    spu_memset(AFX_CONTROL_BASE, 0, AFX_AICA_RAM_SIZE - AFX_CONTROL_BASE);
    g_queue_head = g_queue_tail_seen = 0;
    upload_words(0, firmware, size);
    spu_enable();
    uint64_t started = timer_ms_gettime64();
    while (timer_ms_gettime64() - started < 1000) {
        uint32_t capabilities = read_spu_word(AFX_STATUS_ADDR + offsetof(afx_status_t, capabilities));
        if (read_spu_word(AFX_STATUS_ADDR + offsetof(afx_status_t, magic)) == AFX_STATUS_MAGIC &&
            read_spu_word(AFX_STATUS_ADDR + offsetof(afx_status_t, abi)) == AFX_ABI_VERSION &&
            read_spu_word(AFX_STATUS_ADDR + offsetof(afx_status_t, layout_id)) == AFX_LAYOUT_ID &&
            read_spu_word(AFX_STATUS_ADDR + offsetof(afx_status_t, asset_base)) == info.asset_base &&
            read_spu_word(AFX_STATUS_ADDR + offsetof(afx_status_t, asset_limit)) == info.asset_limit &&
            read_spu_word(AFX_STATUS_ADDR + offsetof(afx_status_t, private_end)) == info.private_end &&
            read_spu_word(AFX_STATUS_ADDR + offsetof(afx_status_t, stack_base)) == info.stack_base &&
            read_spu_word(AFX_STATUS_ADDR + offsetof(afx_status_t, error)) == AFX_OK &&
            (capabilities & AFX_CAP_BOOTSTRAP)) {
            /* Status reaches the host only through the interrupt. */
            if (!host_irq_start()) { spu_disable(); return -AFX_TIMEOUT; }
            if (!allocator_reset(info.asset_base)) { stop_driver(); return -AFX_NO_HOST_RAM; }
            maps_reset();
            g_ready = true;
            g_lifecycle = (capabilities & AFX_CAP_LIFECYCLE) != 0;
            return AFX_OK;
        }
    }
    spu_disable();
    g_dynamic_base = 0;
    return -AFX_TIMEOUT;
}
void afx_shutdown(void) {
    g_ready = g_lifecycle = false;
    stop_driver();
    (void)allocator_reset(0);
}
uint32_t afx_status_heartbeat(void) {
    return read_spu_word(AFX_STATUS_ADDR + offsetof(afx_status_t, heartbeat));
}
uint32_t afx_status_timer_ticks(void) {
    return read_spu_word(AFX_STATUS_ADDR + offsetof(afx_status_t, timer_ticks));
}
uint32_t afx_status_max_lateness(void) {
    return read_spu_word(AFX_STATUS_ADDR + offsetof(afx_status_t, max_lateness));
}
