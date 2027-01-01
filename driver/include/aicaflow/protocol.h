/* Shared host/firmware wire ABI. */
#ifndef AICAFLOW_PROTOCOL_H
#define AICAFLOW_PROTOCOL_H
#include <aicaflow/format.h>
#include <aicaflow/limits.h>
#include <aicaflow/result.h>

/* ABI 18: INSTANCE_GAIN's value carries a number of hardware ticks above the
 * gain, and the firmware moves the gain there in a straight line over them
 * (AFX_GAIN_RAMP_VALUE); an ABI 17 firmware requires the gain alone. ABI 17: a NOTE whose bank slot the host has emptied (a zero bank table
 * entry) is skipped, where an ABI 16 firmware ends the flow with an error;
 * the host fills the slot again while the flow plays. ABI 16: a command is as many words as it has to say, eight at most, and
 * the host writes no more of the ring's entry: STOP, PAUSE and RECYCLE are
 * two, INSTANCE_GAIN and INSTANCE_TEMPO carry their value where the others
 * have a sequence, and a PATCH of one field is two words as well
 * (AFX_PATCH_SINGLE); a PATCH of more has its channel and mask in one word
 * and up to 10 values. ABI 15: a command is 32 bytes, an 8-byte header and a 24-byte payload,
 * and the ring holds 64 of them; ACTIVATE packs its fields into bits, with
 * the low 16 bits of its start tick; a PATCH carries up to 8 values and a
 * LANE_SET 16 lanes; the status block is 96 bytes, so that the observed
 * records, channel maps and runtime slots after it start on 32 bytes. ABI 14: songs (AFX_FLAG_SONG): sections in an order, joined by NEXT and
 * playing from a voice pool with a runtime block per instance when a join
 * starts a new play (AFX_FLAG_POOL); LOOP is gone, which an ABI 13 firmware
 * still runs; ABI 13: a flow with AFX_FLAG_BANKS plays samples from up to four banks,
 * which an ABI 12 firmware refuses at activation; ABI 12: a PATCH command on a channel that has not sounded since activation
 * holds for that channel's first NOTE, which an ABI 11 firmware lets overwrite
 * it; ABI 11: AFX_LANE_PITCH, which an ABI 10 firmware ignores; ABI 10: the
 * executor decodes the compact PATCH_ENV and PATCH_ENV_LEVEL forms, which an ABI 9 firmware rejects as bad commands; ABI 9: a looping flow (AFX_OP_LOOP) reports each loop through its observed
 * state word, which carries the loop count above the state; ABI 8 reported
 * status back by interrupt through an event ring; ABI 7 brought
 * bank-relative playback, compact state and allocated DSP rings.
 * Firmware/host must match.
 * Shared with the assembler and linker. All wire integers are LE. */
#define AFX_ABI_VERSION 18
#define AFX_FIRMWARE_MAGIC 0x32524641
#define AFX_STATUS_MAGIC 0x32534641
#define AFX_LAYOUT_ID 0x20261213
#define AFX_FIRMWARE_INFO_OFFSET 0x20
#define AFX_FIRMWARE_INFO_BYTES 32
#define AFX_AICA_RAM_SIZE 0x200000
#define AFX_AICA_REG_BASE 0x800000
#define AFX_AICA_CHANNEL_COUNT 64
#define AFX_AICA_CHANNEL_REG_STRIDE 0x80
#define AFX_MAX_FLOW_SLOTS 64
#define AFX_CONTROL_BASE 0x1fcec0
/* DSP rings are scene-owned arena allocations, aligned to RBP's 2 KiB units.
 * RBL 0..3 selects 16/32/64/128 KiB. Programs may also use no external RAM. */
#define AFX_DSP_BYTES 0x20000
#define AFX_DSP_MIN_BYTES 0x4000
#define AFX_DSP_RING_ALIGN 2048
#define AFX_DSP_RING_NONE 4u
#define AFX_ASSET_MAX AFX_CONTROL_BASE
#define AFX_UPLOAD_ALIGN 32
/* One bank table entry (format.h: AFX_BANK_TABLE_BYTES, one u32 per slot):
 * the bank's AICA byte address and its payload length rounded up to 32
 * bytes, both divided by 32. Zero for an unused slot; slot 0 is unused, since
 * the activation carries that bank. */
#define AFX_BANK_TABLE_ENTRY(base, bytes) \
    (((uint32_t)(base) >> 5) | ((((uint32_t)(bytes) + 31u) >> 5) << 16))
#define AFX_STATUS_ADDR AFX_CONTROL_BASE
#define AFX_STATUS_BYTES 96
/* Keep the producer, consumer and command array on 32-byte boundaries. */
#define AFX_QUEUE_ADDR (AFX_AICA_RAM_SIZE - AFX_QUEUE_HEADER_BYTES - AFX_CMD_QUEUE_CAPACITY * AFX_CMD_BYTES)
#define AFX_CMD_QUEUE_CAPACITY 64
#define AFX_CMD_BYTES 32
#define AFX_CMD_PAYLOAD_BYTES 24
#define AFX_CMD_PAYLOAD_WORDS (AFX_CMD_PAYLOAD_BYTES / 4)
#define AFX_QUEUE_HEADER_BYTES 64
#define AFX_OBSERVED_ADDR (AFX_STATUS_ADDR + AFX_STATUS_BYTES)
#define AFX_OBSERVED_BYTES 32
#define AFX_CHANNEL_MAP_ARENA_ADDR (AFX_OBSERVED_ADDR + AFX_MAX_FLOW_SLOTS * AFX_OBSERVED_BYTES)
#define AFX_CHANNEL_MAP_ARENAS 5
#define AFX_CHANNEL_MAP_ENTRIES 64
#define AFX_CHANNEL_MAP_ENTRY_BYTES 1
#define AFX_CHANNEL_MAP_ALLOC_ALIGN 4
#define AFX_CHANNEL_MAP_ARENA_SIZE (AFX_CHANNEL_MAP_ENTRIES * AFX_CHANNEL_MAP_ENTRY_BYTES)
#define AFX_PRIVATE_BASE (AFX_CHANNEL_MAP_ARENA_ADDR + AFX_CHANNEL_MAP_ARENAS * AFX_CHANNEL_MAP_ARENA_SIZE)
#define AFX_CLOCK_BASE (AFX_QUEUE_ADDR - 32)
#define AFX_AICA_TIMER_TICK_ADDR AFX_CLOCK_BASE
/* The main stack starts on a multiple of its size, so that sp & (size - 1) is its fill. The exception
 * stacks above it hold nothing today: the handlers in crt0.s take no stack. */
#define AFX_EXCEPTION_STACK_BYTES 128
#define AFX_MAIN_STACK_BYTES 1024
#define AFX_STACK_BASE ((AFX_CLOCK_BASE - AFX_MAIN_STACK_BYTES - 4 * AFX_EXCEPTION_STACK_BYTES) \
                        & ~(AFX_MAIN_STACK_BYTES - 1))
#define AFX_SVC_STACK_TOP (AFX_STACK_BASE + AFX_MAIN_STACK_BYTES)
#define AFX_FIQ_STACK_TOP (AFX_SVC_STACK_TOP + AFX_EXCEPTION_STACK_BYTES)
#define AFX_IRQ_STACK_TOP (AFX_FIQ_STACK_TOP + AFX_EXCEPTION_STACK_BYTES)
#define AFX_ABT_STACK_TOP (AFX_IRQ_STACK_TOP + AFX_EXCEPTION_STACK_BYTES)
#define AFX_UND_STACK_TOP (AFX_ABT_STACK_TOP + AFX_EXCEPTION_STACK_BYTES)
#define AFX_STACK_PATTERN 0xa5a5a5a5
#define AFX_TIMER_RELOAD 212

#ifndef __ASSEMBLER__
#include <stddef.h>
#include <stdint.h>

typedef uint32_t afx_handle_t;
#define AFX_HANDLE_INVALID 0u
#define AFX_DSP_SCENE_REFERENCE UINT32_MAX
/* ENABLE may delegate initial ring contents to SH4 after acknowledgement. */
#define AFX_DSP_FLAG_HOST_INIT 2u
/* Index+1 in low half, nonzero generation in high half; retire on wrap.
 * Handle type is host-side, not encoded. Flow references use the same encoding. */
#define AFX_MAKE_HANDLE(index, generation) (((uint32_t)(generation) << 16) | ((index) + 1u))
#define AFX_HANDLE_INDEX(handle) (((handle) & 0xffffu) - 1u)
#define AFX_HANDLE_GENERATION(handle) ((handle) >> 16)

enum { AFX_FREE, AFX_RUNNING, AFX_PAUSED, AFX_PARKED, AFX_DONE, AFX_ERROR };
/* The observed state word: the AFX_* state in the low byte and, for a live
 * instance (RUNNING, PAUSED, PARKED), the number of LOOPs it has taken above
 * it, so each loop is news. DONE, ERROR and FREE records carry the plain state. */
#define AFX_STATE_MASK 0xffu
#define AFX_STATE_LOOPS_SHIFT 8u
enum {
    AFX_CMD_NOP, AFX_CMD_ACTIVATE, AFX_CMD_STOP, AFX_CMD_PAUSE,
    AFX_CMD_REBUILD, AFX_CMD_RECYCLE, AFX_CMD_PATCH, AFX_CMD_INSTANCE_GAIN,
    AFX_CMD_INSTANCE_TEMPO, AFX_CMD_LANE_SET, AFX_CMD_DSP_ENABLE, AFX_CMD_DSP_DISABLE
};
#define AFX_KEYON 0x4000u
#define AFX_KEYON_EXECUTE 0x8000u
#define AFX_EXECUTOR_MAX_EVENTS_PER_PASS 32u
#define AFX_EXECUTOR_MAX_COMMANDS_PER_PASS 8u
#define AFX_MAX_GAIN_RAMPS 16u
#define AFX_GAIN_RAMP_MAX_TICKS 0xffffu
#define AFX_GAIN_RAMP_VALUE(gain, ticks) ((uint32_t)(gain) | (uint32_t)(ticks) << 8)
enum { AFX_LANE_GAIN, AFX_LANE_MUTE, AFX_LANE_PAN, AFX_LANE_DSP_SEND, AFX_LANE_PITCH,
       AFX_LANE_MODIFIER_COUNT };
enum { AFX_CAP_BOOTSTRAP = 1, AFX_CAP_LIFECYCLE = 2, AFX_CAP_PLAYBACK = 4, AFX_CAP_DSP = 8, AFX_CAP_DSP_HOST_INIT = 16 };
/* The firmware reports news to the host: an observation whose reference,
 * state, sequence or result changed. A RUNNING record that only moved its
 * position, deadline or detail is not news. It appends the slot index to the
 * event ring in the queue header, then raises the main-CPU software interrupt
 * (MCIPD bit 5). It also raises the interrupt once after boot, and the host
 * does not start without seeing it. */
#define AFX_AICA_MCIEB 0x28b4u /* Main-CPU interrupt enable. */
#define AFX_AICA_MCIPD 0x28b8u /* Main-CPU interrupt pending; the ARM7 sets bit 5. */
#define AFX_AICA_MCIRE 0x28bcu /* Main-CPU interrupt reset. */
#define AFX_AICA_MCI_SCPU 0x20u /* The software interrupt bit in all three. */

typedef struct {
    uint32_t magic; /* AFX_FIRMWARE_MAGIC identifies a driver image. */
    uint32_t abi; /* Required host/firmware ABI version. */
    uint32_t layout_id; /* Fixed AICA RAM layout identifier. */
    uint32_t load_bytes; /* Firmware bytes to upload at AICA address zero. */
    uint32_t asset_base; /* First usable AICA asset byte address, upload-aligned. */
    uint32_t asset_limit; /* Exclusive fixed asset-arena ceiling, including DSP allocations. */
    uint32_t private_end; /* Exclusive end of ARM7 private data/BSS in AICA RAM. */
    uint32_t stack_base; /* Lowest reserved stack byte address in AICA RAM. */
} afx_firmware_info_t;

/* An entry of the command ring. A command is its first words: the host
 * writes as many as the command has and the firmware reads no more, so the
 * words after them are what an earlier command left there.
 *   STOP, PAUSE, RECYCLE         word, sequence
 *   INSTANCE_GAIN, _TEMPO        word, value
 *   PATCH with AFX_PATCH_SINGLE  word, value (AFX_PATCH_SINGLE_WORD)
 *   PATCH                        word, sequence, target, a word for each two values
 *   DSP_ENABLE, DSP_DISABLE      word, sequence, afx_dsp_payload_t
 *   REBUILD                      word, sequence, afx_rebuild_payload_t
 *   LANE_SET                     word, sequence, first_lane, mask, the values' words up to the mask's last lane
 *   ACTIVATE                     word, sequence, six words (afx_activation_pack) */
typedef struct {
    uint32_t word; /* AFX_CMD_WORD: opcode, flags and reference. */
    union {
        uint32_t sequence; /* Host-assigned command sequence for completion matching. */
        uint32_t value; /* Of a command that reports nothing under a sequence of its own. */
    };
    union { /* Opcode-specific payload. */
        uint8_t payload[AFX_CMD_PAYLOAD_BYTES];
        uint32_t payload_words[AFX_CMD_PAYLOAD_WORDS]; /* Little-endian, as both CPUs. */
    };
} afx_cmd_t;
/* The words of a command with payload_bytes of payload. */
#define AFX_CMD_WORDS(payload_bytes) (2u + ((payload_bytes) + 3u) / 4u)
/* A command's first word: the AFX_CMD_* opcode in bits 0-3, its options in
 * bits 4-7, and its reference: the handle's index + 1 in bits 8-15 and its
 * generation in bits 16-31. AFX_CMD_DSP_SLOT stands for
 * AFX_DSP_SCENE_REFERENCE, whose index + 1 is past any slot's. */
#define AFX_CMD_OPCODE_MAX 15u
#define AFX_CMD_FLAGS_MAX 15u
#define AFX_CMD_DSP_SLOT 0xffu
#define AFX_CMD_WORD(opcode, flags, reference)                                          \
    ((uint32_t)(opcode) | ((uint32_t)(flags) << 4) |                                     \
     ((reference) == AFX_DSP_SCENE_REFERENCE ? (AFX_CMD_DSP_SLOT << 8) | 0xffff0000u     \
                                             : (((reference) & 0xffu) << 8) |              \
                                                   ((reference) & 0xffff0000u)))
#define AFX_CMD_WORD_OPCODE(word) ((word) & 15u)
#define AFX_CMD_WORD_FLAGS(word) (((word) >> 4) & 15u)
#define AFX_CMD_WORD_REFERENCE(word)                                                    \
    ((((word) >> 8) & 0xffu) == AFX_CMD_DSP_SLOT ? AFX_DSP_SCENE_REFERENCE                \
                                               : ((word) & 0xffff0000u) | (((word) >> 8) & 0xffu))
/* A reference a command can carry: none (0), the DSP scene's, or a handle
 * whose index + 1 fits the slot byte. */
#define AFX_CMD_REFERENCE_OK(reference)                                                 \
    ((reference) == AFX_DSP_SCENE_REFERENCE || ((reference) & 0xffffu) < AFX_CMD_DSP_SLOT)
/* Slot indices the ARM7 reports news for; a power of two. */
#define AFX_EVENT_CAPACITY 16u
typedef struct {
    /* SH-4-written region. */
    volatile uint32_t head; /* Command producer counter; wraps modulo 2^32. */
    volatile uint32_t event_tail; /* Event consumer counter; wraps modulo 2^32. */
    uint32_t reserved_head[6]; /* Padding keeps the two writers in separate 32-byte regions. */
    /* ARM7-written region. */
    volatile uint32_t tail; /* Command consumer counter; wraps modulo 2^32. */
    volatile uint32_t event_head; /* Event producer counter; wraps modulo 2^32. */
    volatile uint32_t event_overflows; /* Events dropped because the ring was full; the host then rereads every record. */
    uint32_t reserved_tail; /* Padding aligns the event ring. */
    volatile uint8_t events[AFX_EVENT_CAPACITY]; /* Slot index per event, at counter modulo capacity. */
    afx_cmd_t commands[AFX_CMD_QUEUE_CAPACITY]; /* Fixed-size ring entries, indexed by counter modulo capacity. */
} afx_cmd_queue_t;
typedef struct {
    volatile uint32_t epoch; /* Publication counter: odd while ARM7 writes, even when stable. */
    volatile uint32_t reference; /* Instance handle; zero denotes a recycled free slot. */
    volatile uint32_t state; /* AFX_FREE/RUNNING/PAUSED/PARKED/DONE/ERROR in the low byte; a live instance's loop count above (AFX_STATE_LOOPS_SHIFT). */
    volatile uint32_t sequence; /* Sequence associated with this observation. */
    volatile uint32_t result; /* Nonnegative afx_result_t from ARM7. */
    volatile uint32_t position; /* Byte offset from the uploaded AFX image base; after a LOOP, its target. */
    volatile uint32_t next_deadline; /* Next scheduled deadline in wrapping hardware timer ticks. */
    volatile uint32_t detail; /* State-specific diagnostic: lateness, channel or error detail. */
} afx_observed_t; /* ARM-only writes; odd epoch while publishing. */
typedef struct {
    uint32_t image_base; /* Absolute AICA byte address of the uploaded AFX image. */
    uint32_t image_size; /* Uploaded image length in bytes. */
    uint32_t stream_offset; /* First instruction byte offset relative to image_base. */
    uint32_t stream_size; /* Instruction stream length in bytes. */
    uint32_t setups_offset; /* Setup-table byte offset relative to image_base. */
    uint32_t setup_count; /* Number of AFX_SETUP_BYTES templates, at most 65536. */
    uint32_t channel_map; /* Absolute AICA byte address of the local-to-physical channel map. */
    uint32_t required_channels; /* Number of map entries/voices to bind, 1..64. */
    uint32_t flags; /* Accepted AFX_FLAG_* playback options. */
    uint32_t start_tick; /* First execution deadline in wrapping hardware timer ticks. */
    uint16_t bank_base_units; /* Bound bank AICA byte address divided by 32; zero without a bank. */
    uint16_t runtime_units; /* With AFX_FLAG_POOL, the instance's runtime block address / 32; else zero. */
    uint32_t bank_bytes; /* Bound bank payload length in bytes; zero for a bankless flow. */
} afx_activation_t;
/* ACTIVATE's payload: afx_activation_t's fields packed into bits, in the
 * order afx_activation_pack writes them, from bit 0 of the payload's first
 * little-endian word. image_base and the bank and runtime addresses go in
 * 32-byte units, channel_map as its offset from AFX_CHANNEL_MAP_ARENA_ADDR,
 * and start_tick as its low 16 bits, which the ARM7 widens around its own
 * clock. setups_offset is implied: the song's image header for
 * AFX_FLAG_SONG, else zero. The bits after them are zero. */
#define AFX_ACTIVATION_BITS 190u
#define AFX_ACTIVATION_SETUPS_OFFSET(flags)                                             \
    (((flags) & AFX_FLAG_SONG) ? AFX_SONG_IMAGE_HEADER_BYTES : 0u)
/* A song with a pool (AFX_FLAG_POOL) runs from a runtime block that the SH-4
 * allocates for the instance and zeroes before activation; then only the
 * ARM7 writes it. The activation's channel map lists the pool's voices; a
 * song's image header is at image_base. Its two executors are runtime slots,
 * each with a 64-entry local-to-physical map (AFX_SONG_UNMAPPED for none);
 * with AFX_FLAG_LANES, the song's lane values follow, a 64-byte row per
 * AFX_LANE_* modifier. */
typedef struct {
    uint32_t newest; /* The executor that plays the newest section, 0 or 1. */
    uint32_t free_low, free_high; /* Pool entries without a local channel. */
    uint32_t reserved[5];
} afx_song_control_t;
#define AFX_SONG_UNMAPPED 0xffu
#define AFX_SONG_EXECUTOR_OFFSET(e) (32u + (e) * 128u)
#define AFX_SONG_MAP_OFFSET(e) (96u + (e) * 128u)
#define AFX_SONG_LANES_OFFSET 288u
#define AFX_SONG_RUNTIME_BYTES(lanes) (AFX_SONG_LANES_OFFSET + ((lanes) ? 5u * 64u : 0u))
/* The values one PATCH carries; the host sends a larger patch as two. */
#define AFX_PATCH_VALUES 10u
typedef struct {
    uint32_t target; /* AFX_PATCH_TARGET: the local channel and the mask of AFX_PATCH_FIELD_MASK's fields, AFX_PATCH_VALUES at most. */
    uint16_t values[AFX_PATCH_VALUES]; /* Selected 16-bit register values in ascending field order. */
} afx_patch_payload_t;
#define AFX_PATCH_TARGET(local_channel, mask) (((uint32_t)(local_channel) << 24) | (mask))
#define AFX_PATCH_TARGET_CHANNEL(target) ((target) >> 24)
#define AFX_PATCH_TARGET_MASK(target) ((target) & 0xffffffu)
/* The bytes of a PATCH's payload with count values. */
#define AFX_PATCH_BYTES(count) (4u + (((count) + 1u) & ~1u) * 2u)
/* A PATCH of one field, with this in the command's flags, has no sequence
 * and no payload: its second word is the channel, the field and the value.
 * What the firmware refuses of it, it reports under the sequence the
 * instance's record has. */
#define AFX_PATCH_SINGLE 1u
#define AFX_PATCH_SINGLE_WORD(local_channel, field, value) \
    (((uint32_t)(local_channel) << 24) | ((uint32_t)(field) << 16) | (value))
#define AFX_PATCH_SINGLE_CHANNEL(word) ((word) >> 24)
#define AFX_PATCH_SINGLE_FIELD(word) (((word) >> 16) & 0xffu)
#define AFX_PATCH_SINGLE_VALUE(word) ((word) & 0xffffu)
typedef struct {
    uint32_t states_address; /* Absolute AICA byte address of temporary restore records. */
    uint32_t state_count; /* Number of afx_restore_channel_t records. */
    uint32_t stream_position; /* Resume byte offset relative to the uploaded AFX image. */
    uint32_t remaining_wait; /* Authored ticks left before the next instruction, not song position. */
    uint32_t next_deadline; /* Hardware timer deadline at which restored execution resumes. */
} afx_rebuild_payload_t;
typedef afx_checkpoint_channel_t afx_restore_channel_t;
typedef struct {
    uint32_t ring_address; /* Allocated, 2 KiB-aligned AICA ring base; zero without a ring. */
    uint32_t ring_bytes; /* 0, 16, 32, 64 or 128 KiB; DISABLE requires both zero. */
} afx_dsp_payload_t;
/* INSTANCE_GAIN's value is the linear instance gain, 0=silent and 255=unity,
 * in its low byte, and above it the hardware ticks the firmware takes to get
 * there in a straight line from the gain the instance has then; zero ticks
 * sets it at once. The firmware steps at most AFX_MAX_GAIN_RAMPS instances at
 * a time, and the host sends no more than that;
 * INSTANCE_TEMPO's is the hardware ticks per authored tick in Q8.8,
 * 256=normal, 16 to 4096. */
/* One command changes up to AFX_LANE_SPAN consecutive lane values. Mask bits
 * select values in the values array by lane-relative index. */
#define AFX_LANE_SPAN 16u
typedef struct {
    uint32_t first_lane; /* First authored lane addressed by mask and values. */
    uint32_t mask; /* Bit n selects lane first_lane+n; bits from AFX_LANE_SPAN up are zero. */
    uint8_t values[AFX_LANE_SPAN]; /* One value per relative lane index, interpreted by the modifier. */
} afx_lane_payload_t;
#define AFX_REBUILD_RUN 1u
typedef struct {
    volatile uint32_t magic; /* AFX_STATUS_MAGIC, published after bootstrap completes. */
    volatile uint32_t abi; /* Running firmware ABI version. */
    volatile uint32_t layout_id; /* Running firmware fixed-layout identifier. */
    volatile uint32_t capabilities; /* Supported AFX_CAP_* features. */
    volatile uint32_t heartbeat; /* Main-loop iteration counter; wraps modulo 2^32. */
    volatile uint32_t timer_ticks; /* Latest main-loop snapshot of the hardware timer clock. */
    volatile uint32_t asset_base; /* First usable AICA asset byte address. */
    volatile uint32_t asset_limit; /* Exclusive fixed asset-arena ceiling, including DSP allocations. */
    volatile uint32_t private_end; /* Exclusive end of ARM7 private data/BSS. */
    volatile uint32_t stack_base; /* Lowest reserved stack byte address. */
    volatile uint32_t error; /* Global nonnegative afx_result_t; AFX_OK when healthy. */
    volatile uint32_t reserved; /* Bootstrap/command diagnostic breadcrumb, despite the legacy name. */
    volatile uint32_t dsp_sequence; /* Last completed DSP scene command sequence. */
    volatile uint32_t dsp_result; /* Nonnegative result of that DSP scene command. */
    volatile uint32_t max_lateness; /* Largest observed playback lateness in hardware timer ticks. */
    volatile uint32_t stack_free[5]; /* Untouched stack bytes measured at boot: SVC, FIQ, IRQ, ABT, UND. */
    uint32_t reserved_tail[4]; /* Zero; pads the block to 32-byte units. */
} afx_status_t; /* ARM owns all fields, magic published last. */
typedef struct {
    uint32_t pc; /* Absolute AICA byte address of the next instruction. */
    uint32_t end; /* Exclusive absolute instruction-stream end address. */
    uint32_t setups; /* Absolute AICA byte address of the setup table. */
    uint32_t setup_count; /* Number of setup templates, at most 65536. */
    uint32_t channel_map; /* Absolute AICA byte address of the byte-sized channel map. */
    uint32_t deadline; /* Next event deadline in wrapping hardware timer ticks. */
    uint32_t remaining_wait; /* Authored wait ticks not yet scheduled, including long-WAIT chunks. */
    uint16_t flags; /* Validated AFX playback flags. */
    uint8_t gain; /* Instance gain, 0=silent and 255=unity. */
    uint8_t lane_count; /* Number of addressable lanes, at most 64. */
    uint32_t reference; /* Instance handle; zero means this runtime slot is unused. */
    uint32_t sequence; /* Lifecycle sequence used when publishing playback state. */
    uint32_t image_base; /* Absolute AICA image base for reporting relative positions. */
    uint32_t stream_start; /* First instruction byte offset relative to image_base. */
    uint32_t max_lateness; /* Largest lateness for this instance in hardware timer ticks. */
    uint32_t bank_end; /* Exclusive absolute bank byte address for sample bounds checks. */
    uint16_t bank_base_units; /* Absolute bank byte address divided by 32. */
    uint16_t tempo_period_q8_8; /* Hardware ticks per authored tick in Q8.8; 256=normal. */
    uint8_t channels; /* Number of bound local channels, 1..64 while active. */
    uint8_t state; /* Current AFX_* playback state. */
    uint8_t tempo_fraction; /* Fractional hardware tick carried between scaled waits, 0..255. */
    uint8_t loops; /* LOOPs taken, modulo 256; published above the state. */
} afx_runtime_slot_t;

/* Bits in and out of a payload's little-endian words, from bit *at on. */
static inline void afx_bits_put(uint32_t words[], uint32_t *at, uint32_t width, uint32_t value) {
    uint32_t bit = *at & 31u, word = *at >> 5;
    words[word] |= value << bit;
    if (bit + width > 32u) words[word + 1u] |= value >> (32u - bit);
    *at += width;
}
static inline uint32_t afx_bits_get(const uint32_t words[], uint32_t *at, uint32_t width) {
    uint32_t bit = *at & 31u, word = *at >> 5;
    uint32_t value = words[word] >> bit;
    if (bit + width > 32u) value |= words[word + 1u] << (32u - bit);
    *at += width;
    return width < 32u ? value & ((1u << width) - 1u) : value;
}
/* ACTIVATE's fields and widths, in payload order. */
#define AFX_ACTIVATION_FIELDS(X)                                                    \
    X(image_units, 16) X(start_tick_low, 16) X(bank_base_units, 16)                \
    X(runtime_units, 16) X(image_size, 21) X(stream_offset, 21) X(stream_size, 21) \
    X(bank_bytes, 21) X(setup_count, 17) X(map_offset, 9) X(required_channels, 7)  \
    X(flags, 9)
/* Packs an activation into a payload; false where a field doesn't fit its
 * bits, image_base or channel_map lies off its grid, or setups_offset isn't
 * the one the flags imply. */
static inline int afx_activation_pack(const afx_activation_t *a, uint32_t words[AFX_CMD_PAYLOAD_WORDS]) {
    uint32_t at = 0;
    for (uint32_t i = 0; i < AFX_CMD_PAYLOAD_WORDS; ++i) words[i] = 0;
    uint32_t map_offset = a->channel_map - AFX_CHANNEL_MAP_ARENA_ADDR;
    uint32_t image_units = a->image_base >> 5, start_tick_low = a->start_tick & 0xffffu;
    uint32_t bank_base_units = a->bank_base_units, runtime_units = a->runtime_units;
    uint32_t image_size = a->image_size, stream_offset = a->stream_offset;
    uint32_t stream_size = a->stream_size, bank_bytes = a->bank_bytes;
    uint32_t setup_count = a->setup_count, required_channels = a->required_channels, flags = a->flags;
    if ((a->image_base & 31u) || a->channel_map < AFX_CHANNEL_MAP_ARENA_ADDR ||
        a->setups_offset != AFX_ACTIVATION_SETUPS_OFFSET(a->flags)) return 0;
#define AFX_ACTIVATION_FIT(name, width) if ((name) >> (width)) return 0;
    AFX_ACTIVATION_FIELDS(AFX_ACTIVATION_FIT)
#undef AFX_ACTIVATION_FIT
#define AFX_ACTIVATION_PUT(name, width) afx_bits_put(words, &at, (width), (name));
    AFX_ACTIVATION_FIELDS(AFX_ACTIVATION_PUT)
#undef AFX_ACTIVATION_PUT
    return 1;
}
/* Replaces a packed activation's start tick, the high half of its first
 * word, so the rest can be packed before the clock is read. */
static inline void afx_activation_set_start_tick(uint32_t words[AFX_CMD_PAYLOAD_WORDS], uint32_t start_tick) {
    words[0] = (words[0] & 0xffffu) | (start_tick << 16);
}
/* Unpacks an activation, with start_tick its low 16 bits; false where the
 * bits after the fields aren't zero. */
static inline int afx_activation_unpack(const uint32_t words[AFX_CMD_PAYLOAD_WORDS], afx_activation_t *a) {
    uint32_t at = 0;
#define AFX_ACTIVATION_GET(name, width) uint32_t name = afx_bits_get(words, &at, (width));
    AFX_ACTIVATION_FIELDS(AFX_ACTIVATION_GET)
#undef AFX_ACTIVATION_GET
    a->image_base = image_units << 5;
    a->image_size = image_size;
    a->stream_offset = stream_offset;
    a->stream_size = stream_size;
    a->setups_offset = AFX_ACTIVATION_SETUPS_OFFSET(flags);
    a->setup_count = setup_count;
    a->channel_map = AFX_CHANNEL_MAP_ARENA_ADDR + map_offset;
    a->required_channels = required_channels;
    a->flags = flags;
    a->start_tick = start_tick_low;
    a->bank_base_units = (uint16_t)bank_base_units;
    a->runtime_units = (uint16_t)runtime_units;
    a->bank_bytes = bank_bytes;
    return at == AFX_ACTIVATION_BITS && !(words[AFX_ACTIVATION_BITS >> 5] >> (AFX_ACTIVATION_BITS & 31u));
}

#if defined(__cplusplus)
#define AFX_ASSERT static_assert
#else
#define AFX_ASSERT _Static_assert
#endif
AFX_ASSERT(sizeof(afx_firmware_info_t) == AFX_FIRMWARE_INFO_BYTES, "firmware manifest");
AFX_ASSERT(sizeof(afx_cmd_t) == AFX_CMD_BYTES, "IPC command");
AFX_ASSERT(sizeof(afx_observed_t) == AFX_OBSERVED_BYTES, "observed record");
AFX_ASSERT(sizeof(afx_activation_t) == 48 && sizeof(afx_runtime_slot_t) == 64, "context");
AFX_ASSERT(sizeof(afx_song_control_t) == 32, "song control");
AFX_ASSERT(sizeof(afx_patch_payload_t) == AFX_CMD_PAYLOAD_BYTES && offsetof(afx_patch_payload_t, values) == 4 &&
           AFX_FIELD_COUNT <= 24,
           "IPC fields");
AFX_ASSERT(sizeof(afx_rebuild_payload_t) == 20 && sizeof(afx_dsp_payload_t) == 8 &&
           sizeof(afx_lane_payload_t) == AFX_CMD_PAYLOAD_BYTES, "IPC transport");
AFX_ASSERT(AFX_ACTIVATION_BITS <= AFX_CMD_PAYLOAD_BYTES * 8u, "packed activation");
AFX_ASSERT(AFX_MAX_FLOW_SLOTS < AFX_CMD_DSP_SLOT && AFX_CMD_LANE_SET <= AFX_CMD_OPCODE_MAX &&
           AFX_CMD_DSP_DISABLE <= AFX_CMD_OPCODE_MAX, "command word");
AFX_ASSERT(sizeof(afx_restore_channel_t) == 40, "prepared channel state");
AFX_ASSERT(AFX_ASSET_MAX == AFX_TARGET_MAX_BANK_BYTES, "public target bank limit");
AFX_ASSERT(offsetof(afx_cmd_queue_t, commands) == AFX_QUEUE_HEADER_BYTES, "IPC payload alignment");
AFX_ASSERT((AFX_CMD_QUEUE_CAPACITY & (AFX_CMD_QUEUE_CAPACITY - 1u)) == 0 &&
           AFX_CMD_QUEUE_CAPACITY > 0, "IPC ring capacity must be a power of two");
AFX_ASSERT(sizeof(afx_cmd_queue_t) == 2112, "64-entry IPC queue");
AFX_ASSERT(offsetof(afx_cmd_queue_t, event_tail) < 32 && offsetof(afx_cmd_queue_t, tail) == 32 &&
           offsetof(afx_cmd_queue_t, events) + AFX_EVENT_CAPACITY == 64, "one 32-byte region per writer");
AFX_ASSERT((AFX_EVENT_CAPACITY & (AFX_EVENT_CAPACITY - 1u)) == 0 && AFX_MAX_FLOW_SLOTS <= 256,
           "byte-sized event ring");
AFX_ASSERT((AFX_CONTROL_BASE & 31u) == 0, "asset ceiling alignment");
AFX_ASSERT(sizeof(afx_status_t) == AFX_STATUS_BYTES, "status layout size");
AFX_ASSERT(AFX_STATUS_ADDR + sizeof(afx_status_t) == AFX_OBSERVED_ADDR, "status/observed adjacency");
AFX_ASSERT((AFX_QUEUE_ADDR & 31u) == 0, "queue alignment");
AFX_ASSERT((AFX_OBSERVED_ADDR & 31u) == 0 && (AFX_CHANNEL_MAP_ARENA_ADDR & 31u) == 0 &&
           (AFX_PRIVATE_BASE & 31u) == 0, "control records on 32 bytes");
AFX_ASSERT((AFX_STACK_BASE & (AFX_MAIN_STACK_BYTES - 1)) == 0, "main stack alignment");
AFX_ASSERT(AFX_QUEUE_ADDR + sizeof(afx_cmd_queue_t) == AFX_AICA_RAM_SIZE, "queue at RAM top");
AFX_ASSERT(AFX_OBSERVED_ADDR + 64 * sizeof(afx_observed_t) == AFX_CHANNEL_MAP_ARENA_ADDR, "observed overlap");
AFX_ASSERT(AFX_CHANNEL_MAP_ARENA_ADDR + AFX_CHANNEL_MAP_ARENAS * AFX_CHANNEL_MAP_ARENA_SIZE == AFX_PRIVATE_BASE, "maps overlap");
AFX_ASSERT(AFX_PRIVATE_BASE + 64 * sizeof(afx_runtime_slot_t) <= AFX_STACK_BASE, "private overlap");
#undef AFX_ASSERT
#endif
#endif
