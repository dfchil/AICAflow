#ifndef AICAFLOW_HOST_INTERNAL_H
#define AICAFLOW_HOST_INTERNAL_H

#include <aicaflow/host.h>
#include <aicaflow/bank.h>
#include <aicaflow/codec.h>

#include <dc/asic.h>
#include <dc/g2bus.h>
#include <dc/spu.h>
#include <kos/cache.h>
#include <kos/mutex.h>
#include <kos/timer.h>
#include <kos/thread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#if defined(__sh__)
#include <malloc.h>
#endif

#ifndef AFX_SPU_RAM_BASE_SH4
#define AFX_SPU_RAM_BASE_SH4 0xa0800000u
#endif

typedef struct {
    uint32_t addr; /* Absolute AICA byte address of an allocator block. */
    uint32_t size; /* Block length in bytes. */
} afx_block_t;
/* On 32 bytes, the SH-4's cache line: a slot starts a line, and the table
 * comes from alloc_aligned. */
typedef struct __attribute__((aligned(32))) {
    bool live; /* Asset handle is available for use. */
    bool retired; /* Slot cannot be reused because its generation would wrap. */
    bool flow; /* Asset contains an executable AFX flow. */
    bool uploading; /* Upload is incomplete; asset cannot yet be activated. */
    bool sample_bank; /* Asset is a contiguous sample-bank payload. */
    bool release_wanted; /* Released by the program; freed when nothing references it. */
    uint16_t generation; /* Handle generation; advanced when a slot is released. */
    uint32_t addr; /* Absolute AICA byte address of asset data. */
    uint32_t size; /* Logical asset data length in bytes, excluding allocation padding. */
    uint32_t allocation_size; /* Backing allocation length in bytes, including padding; zero in a scene's block. */
    uint32_t references; /* Outstanding instance/dependent-asset references preventing release. */
    uint32_t upload_cursor; /* Logical bytes uploaded so far. */
    uint8_t *checkpoints; /* Owned SH-4 copy of the optional checkpoint payload; never sent to ARM7. */
    uint32_t checkpoints_size; /* Checkpoint payload length in bytes. */
    uint32_t peak_commands; /* Peak authored command count between WAIT boundaries. */
    uint32_t peak_register_writes; /* Peak register-write budget between WAIT boundaries. */
    afx_asset_t bank; /* Sole retained sample-bank handle, or AFX_ASSET_INVALID. */
    uint32_t flags; /* Authored AFX_FLAG_* playback options. */
    uint32_t stream_offset; /* First instruction byte offset within the AICA image. */
    uint32_t stream_size; /* Instruction-stream length in bytes. */
    uint32_t setup_count; /* Number of setup templates at the image start. */
    uint32_t required_channels; /* Number of local voices required by this flow. */
    uint32_t control_id; /* Identity matched against the optional AFC sidecar. */
    uint32_t bank_id_low; /* Low half of the authored bank identity. */
    uint32_t bank_id_high; /* High half of the authored bank identity. */
    uint32_t loop_index; /* A song's loop index; AFX_SONG_NO_LOOP for a flow or a song that ends. */
} afx_asset_slot_t;
#if defined(__sh__)
_Static_assert(sizeof(afx_asset_slot_t) == 96, "SH-4 asset bookkeeping size: 84 bytes on 32");
#endif
/* The banks of slots 1 and up of one AFX_FLAG_BANKS flow; slot 0 is the
 * asset's bank. Only such flows have a record, so asset slots keep their size.
 * A slot's bank may change while the flow plays (afx_flow_bank_bind), so the
 * record keeps what any bank there must be: its identity and size. */
typedef struct {
    uint32_t flow; /* Index of the flow in g_assets. */
    afx_asset_t banks[AFX_MAX_FLOW_BANKS - 1u]; /* Retained bank handles; invalid while empty and past the flow's count. */
    uint32_t ids[AFX_MAX_FLOW_BANKS - 1u][2]; /* The file's identity of each slot, low then high; zero past the count. */
    uint32_t need[AFX_MAX_FLOW_BANKS - 1u]; /* Bytes the flow's samples reach in each slot's bank. */
} afx_flow_banks_t;
/* An instance slot's next handle generation. It wraps past 0 (no handle has
 * generation 0) instead of retiring the slot: games start millions of one-shots
 * per boot, and a retired slot is never usable again. A handle kept after its
 * instance ended can then name a new instance, but only once its slot has been
 * reused 65,535 times. */
static inline uint16_t afx_next_instance_generation(uint16_t generation) {
    return generation == UINT16_MAX ? 1u : (uint16_t)(generation + 1u);
}
/* On 32 bytes, the SH-4's cache line, in lines: what every call and
 * host_events read first, then the cached status, then the ended one. */
typedef struct __attribute__((aligned(32))) {
    bool live; /* Instance handle is allocated. */
    bool pending; /* Waiting for a lifecycle/rebuild command observation. */
    bool recycling; /* Waiting for RECYCLE acknowledgement before releasing the slot. */
    bool recycle_wanted; /* Ended; RECYCLE still to be queued (the queue was full). */
    bool recycle_refused; /* The firmware refused RECYCLE; do not ask again. */
    uint8_t ending; /* AFX_CMD_STOP or AFX_CMD_PAUSE asked for and not yet acknowledged; 0 for none. */
    bool ending_queued; /* That command is in the ring; false while a full ring holds it back. */
    uint8_t required_channels; /* Number of local channels owned by this instance. */
    uint16_t generation; /* Generation encoded in the instance handle. */
    uint8_t map_arena; /* Index of the channel-map arena containing this map. */
    uint8_t map_offset; /* Byte offset within that channel-map arena. */
    uint32_t asset_index; /* Index of the retained flow in g_assets. */
    uint32_t map_addr; /* Absolute AICA byte address of the uploaded channel map. */
    uint32_t observed_epoch; /* Last stable publication read; reset with the slot. */
    uint64_t channel_mask; /* Bit n marks physical AICA channel n owned by this instance. */
    afx_instance_status_t status; /* Latest accepted ARM7 observation, cached on SH-4. */
    afx_instance_status_t ended; /* The status it ended with, while RECYCLE is acknowledged. */
    uint32_t staging_addr; /* Temporary AICA restore-state allocation; zero when absent. */
    uint32_t runtime_addr; /* A pool song's runtime block (AFX_SONG_RUNTIME_BYTES); zero otherwise. */
    uint32_t start_tick; /* Initial scheduled start time in hardware timer ticks. */
} afx_instance_slot_t;
_Static_assert(offsetof(afx_instance_slot_t, status) == 32 && offsetof(afx_instance_slot_t, ended) == 64 &&
               sizeof(afx_instance_slot_t) == 128, "instance slot lines");

extern uint32_t g_dynamic_base, g_asset_limit;
extern afx_block_t *g_free_blocks, *g_allocs;
extern uint32_t g_free_count, g_free_capacity, g_alloc_count, g_alloc_capacity;
extern afx_asset_slot_t *g_assets;
extern uint32_t g_asset_capacity;
extern afx_flow_banks_t *g_flow_banks;
extern uint32_t g_flow_bank_count, g_flow_bank_capacity;
extern afx_instance_slot_t g_instances[AFX_MAX_FLOW_SLOTS];
extern uint64_t g_available_channels, g_map_used[AFX_CHANNEL_MAP_ARENAS];
/* Bit n is set for a live slot n, and for one whose RECYCLE waits for room
 * in the ring: what a search or an interrupt needs of the slots, without
 * reading each. */
extern uint64_t g_live_slots, g_recycles_held;
/* The lowest slot of a set that is not empty. The SH-4 counts no zeros, so
 * the empty half goes at once and the rest a bit at a time. */
static inline uint32_t afx_lowest_slot(uint64_t slots) {
    uint32_t half = (uint32_t)slots, index = 0;
    if (!half) {
        half = (uint32_t)(slots >> 32);
        index = 32;
    }
    for (; !(half & 1u); half >>= 1) ++index;
    return index;
}
extern uint32_t g_next_sequence, g_queue_head, g_queue_tail_seen;
extern uint32_t g_endings_held; /* Instances whose STOP or PAUSE waits for room in the ring. */
extern uint64_t g_gain_ramps; /* Instance slots counted as ramping their gain (instance.c). */
extern bool g_dsp_scene, g_ready, g_lifecycle;
extern uint32_t g_dsp_ring; /* DSP delay ring; retained until stop is acknowledged. */
extern uint32_t g_dsp_ring_bytes; /* Bytes of the ring in use. */
extern bool g_dsp_ring_placed; /* The ring is a scene's; it is not an allocation of its own. */
extern uint16_t g_dsp_return_left, g_dsp_return_right;
extern volatile bool g_upload_dma_done;
extern afx_asset_t g_upload_dma_asset;
extern uint32_t g_upload_dma_bytes, g_upload_dma_offset;
extern bool g_upload_dma_stream;
extern mutex_t g_host_mutex;
extern uint32_t const g_spu_base;

/* Set while an upload holds the host lock, which it holds for the whole
 * transfer. Only the holder writes it. */
extern volatile bool g_host_long_hold;
/* A call that finds the lock held waits for it, a millisecond at a time,
 * unless an upload holds it: then it reports busy rather than stall the
 * program for the transfer. Another call or the event thread holds it only
 * briefly. */
static inline bool host_lock(void) {
    for (;;) {
        if (!mutex_trylock(&g_host_mutex)) return true;
        if (g_host_long_hold) return false;
        if (!mutex_lock_timed(&g_host_mutex, 1)) return true;
    }
}
static inline void host_unlock(mutex_t **guard) { if (*guard) mutex_unlock(*guard); }
#define HOST_GUARD(failure) \
    mutex_t *host_guard __attribute__((cleanup(host_unlock))) = NULL; \
    if (!host_lock()) return failure; \
    host_guard = &g_host_mutex
/* HOST_GUARD for an upload: the flag is up from the lock's taking until just
 * before it is given back. An upload inside another keeps it up. */
static inline bool host_long_begin(void) {
    bool outer = g_host_long_hold;
    g_host_long_hold = true;
    return outer;
}
static inline void host_long_end(bool *outer) { g_host_long_hold = *outer; }
#define HOST_GUARD_LONG(failure) \
    HOST_GUARD(failure); \
    bool host_long_outer __attribute__((cleanup(host_long_end))) = host_long_begin()

uint32_t align_up(uint32_t value, uint32_t align);
bool in_asset_arena(uint32_t address, uint32_t size);
bool allocation_diagnostic(uint32_t size, uint32_t align, afx_mem_diagnostic_t *out);
bool reserve_assets(uint32_t need);
bool allocator_reset(uint32_t dynamic_base);
bool free_allocation(uint32_t address);
bool resolve_asset(afx_asset_t asset, uint32_t *index);
afx_asset_t reserve_asset(uint32_t size, uint32_t align, bool live);
/* An asset at address in a scene's block, with no allocation of its own; the
 * scene frees it, and afx_asset_free() refuses it. */
afx_asset_t place_asset(uint32_t address, uint32_t size, bool live);
/* Frees an asset that failed to load, placed or not. */
void discard_asset(afx_asset_t asset);
/* Frees an unreferenced asset and drops its reference to its bank. */
int free_asset_slot(uint32_t index);
/* Drops one reference, and frees an asset the program released once it has none. */
void asset_unreference(uint32_t index);
/* Records the banks of slots 1 and up of a flow; false without host RAM. */
bool flow_banks_add(uint32_t flow, const afx_asset_t banks[AFX_MAX_FLOW_BANKS - 1u],
                    const uint32_t ids[AFX_MAX_FLOW_BANKS - 1u][2], const uint32_t need[AFX_MAX_FLOW_BANKS - 1u]);
/* The bank a flow plays from in a slot, or AFX_ASSET_INVALID. */
afx_asset_t flow_bank(uint32_t flow, uint32_t slot);

/* Uploads sample data as a bank: to a new allocation, or to place in a scene's block. */
int flow_bank_header(const void *data, uint32_t size, afx_file_header_t *out);
int sample_bank_upload(const void *data, uint32_t bytes, uint32_t place, afx_asset_t *out);
/* Loads an AFB file as afx_bank_load_memory(), or to place, refusing a payload
 * larger than place_bytes. */
int bank_upload(afx_bank_t *bank, const void *data, uint32_t size, uint32_t place, uint32_t place_bytes);
/* Uploads a flow as afx_flow_upload(), or to place, refusing an image larger
 * than place_bytes. */
int flow_upload(const afx_bank_t *const banks[], uint32_t count, const void *data, uint32_t size,
                uint32_t place, uint32_t place_bytes, afx_asset_t *out);

/* Forgets every scene; the allocator is reset with them. */
void scenes_reset(void);
/* Whether address is the start of a scene's block. */
bool scene_block(uint32_t address);
/* A placed asset at address was freed; the last one frees a released scene's block. */
void scene_asset_freed(uint32_t address);
/* A loaded scene's DSP ring of at least bytes, or zero. */
uint32_t scene_ring(uint32_t bytes);

/* Set by stream.c when a stream is first opened; null in a program without
 * streams. Whether a stream's batch owns the sound DMA channel; an upload's
 * transfer ended, so a waiting stream may take the channel; forget every stream. */
extern bool (*g_stream_dma_active)(void);
extern void (*g_stream_dma_kick)(void);
extern void (*g_streams_reset)(void);

void upload_dma_wait(void);
void upload_dma_complete(void *ignored);
void *upload_image_alloc(uint32_t size);
uint32_t read_spu_word(uint32_t address);
/* The same, for a caller holding g2_lock_scoped(). */
uint32_t read_spu_word_raw(uint32_t address);
void upload_words(uint32_t address, const void *data, uint32_t size);

void maps_reset(void);
bool resolve_instance(afx_instance_t instance, uint32_t *index);
void release_instance_preserving_generation(uint32_t index);

uint32_t new_sequence(void);
/* Queues one command after any STOP or PAUSE a full ring held back. */
int enqueue(uint32_t opcode, uint32_t reference, uint32_t sequence,
            uint32_t flags, const void *payload, uint32_t payload_size);
/* Queues one command as it is: -AFX_IPC_FULL when the ring has no room. */
int queue_command(uint32_t opcode, uint32_t reference, uint32_t sequence,
                  uint32_t flags, const void *payload, uint32_t payload_size);
/* The same, for a caller holding g2_lock_scoped(). */
int queue_command_locked(uint32_t opcode, uint32_t reference, uint32_t sequence,
                         uint32_t flags, const void *payload, uint32_t payload_size);
/* Whether the ring has room for this many more commands. */
bool queue_has_room(uint32_t commands);
/* Queues the STOPs and PAUSEs a full ring held back, in slot order, until it is full again. */
void endings_send(void);
/* Reads a slot's record if it was published since *last_epoch. out holds
 * the status last taken, and keeps its position, deadline and detail where
 * the record's are not read: see read_observed(). whole reads them always. */
bool read_observed(uint32_t index, uint32_t *last_epoch, afx_instance_status_t *out, bool whole);

/* Takes one slot's new observation, if it published one, and acts on it:
 * releases a recycled slot, and recycles one that ended. Called with the host
 * lock held; ended instances are reported by events_report_ended(). */
bool update_slot(uint32_t index);
/* Calls the loop callback for instances update_slot saw loop, then the end
 * callback for those it released; without the lock. */
void events_report_ended(void);

#endif
