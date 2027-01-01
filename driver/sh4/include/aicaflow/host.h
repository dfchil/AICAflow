#ifndef AICAFLOW_HOST_H
#define AICAFLOW_HOST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <aicaflow/protocol.h>
#include <aicaflow/dsp.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AFX_ASSET_INVALID 0u

typedef uint32_t afx_asset_t;
typedef uint32_t afx_instance_t;

typedef struct {
    uint32_t reference; /* Generation-bearing instance handle from ARM7. */
    uint32_t state; /* Current observed AFX_* playback state. */
    uint32_t sequence; /* Sequence associated with the latest accepted observation. */
    uint32_t result; /* Nonnegative ARM7 afx_result_t, unlike negative host API failures. */
    uint32_t position; /* Instruction byte offset relative to the uploaded AFX image. */
    uint32_t next_deadline; /* Next event deadline in wrapping hardware timer ticks. */
    uint32_t detail; /* State-specific diagnostic: lateness, channel or error detail. */
    uint32_t loops; /* LOOPs the instance has taken (modulo 256), as last reported. */
} afx_instance_status_t;

typedef struct {
    uint32_t total_bytes; /* Asset arena size in bytes, including space used by DSP allocations. */
    uint32_t used_bytes; /* Allocated bytes in the asset arena. */
    uint32_t free_bytes; /* Total unallocated bytes in the asset arena. */
    uint32_t largest_free_block; /* Largest contiguous free range in bytes. */
    uint32_t free_block_count; /* Number of free ranges tracked by the allocator. */
    uint32_t active_allocations; /* Number of live AICA allocations. */
    uint32_t dynamic_base; /* First usable AICA asset byte address. */
    uint32_t asset_limit; /* Exclusive current AICA asset ceiling. */
} afx_mem_stats_t;
enum {
    AFX_MEM_AVAILABLE,
    AFX_MEM_FRAGMENTED,
    AFX_MEM_EXHAUSTED
};
typedef struct {
    uint32_t requested_bytes; /* Caller-requested allocation size in bytes. */
    uint32_t aligned_bytes; /* Requested size rounded to the 32-byte upload granularity. */
    uint32_t free_bytes; /* Total currently free asset bytes. */
    uint32_t largest_free_block; /* Largest free range in bytes, before start-address alignment. */
    uint32_t result; /* AFX_MEM_AVAILABLE, AFX_MEM_FRAGMENTED or AFX_MEM_EXHAUSTED. */
} afx_mem_diagnostic_t;
typedef struct {
    uint32_t peak_commands; /* Peak authored commands between WAIT boundaries. */
    uint32_t peak_register_writes; /* Peak register writes between WAIT boundaries. */
} afx_work_profile_t;

/* The block size afx_bank_load_file uses for each SH-4 -> AICA DMA transfer.
 * Every byte, including final zero padding, uses DMA. */
#define AFX_UPLOAD_DMA_STEP_BYTES 65536u
/* Init/shutdown require all other host calls to be quiescent. Other host APIs
 * serialize bookkeeping and publication with a recursive lock. A call that
 * finds it held waits, as another call or AICAflow's event thread holds it
 * only briefly, except while an upload holds it for its whole transfer (a
 * bank, flow, seek index, scene, scene slot, DSP program or afx_mem_upload):
 * then the call returns AFX_BUSY at once and changes nothing. Every
 * operation that can fail returns 0 on success and a negative afx_result_t on
 * failure. Handle/address getters use 0 only for an invalid query result.
 * Upload and seek hold the lock for their complete call. Status
 * timer/heartbeat reads are independent G2 reads.
 * Integer result APIs return 0 or negative afx_result_t; firmware must match. */
/* afx_init takes the AICA's interrupt (KOS event ASIC_EVT_SPU_IRQ) for
 * status reports and keeps it until afx_shutdown. It returns -AFX_TIMEOUT if
 * the firmware's boot report does not arrive through it. */
int afx_init(const void *arm7_firmware, uint32_t firmware_size);
void afx_shutdown(void);

uint32_t afx_mem_alloc(uint32_t size, uint32_t align);
int afx_mem_free(uint32_t spu_addr);
int afx_mem_upload(uint32_t spu_addr, const void *data, uint32_t size);
int afx_mem_stats(afx_mem_stats_t *out_stats);
int afx_mem_diagnose(uint32_t size, uint32_t align, afx_mem_diagnostic_t *out_diagnostic);

/* Upload one contiguous sample-bank region. AFB loading owns the only public
 * sample allocation path; AFX relocations bind directly to its byte offsets. */
/* Synchronous: aligned full cache lines use the caller buffer directly for DMA.
 * Keep its contents stable until return; partial tails and unaligned input
 * use bounded staging, without reading beyond the supplied byte count. */
int afx_sample_bank_upload(const void *data, uint32_t bytes, afx_asset_t *out_bank);
/* Stream one backing allocation from caller-owned, aligned buffers. Begin one
 * DMA, fill another buffer while it runs, then poll and submit the next chunk.
 * Every chunk but the last must be a multiple of 32 bytes. Only one stream
 * upload can be in flight, and these calls are not thread-safe: load banks
 * from one thread at a time. */
int afx_sample_bank_stream_begin(uint32_t bytes, afx_asset_t *out_bank);
int afx_sample_bank_stream_dma_begin(afx_asset_t bank, uint32_t byte_offset,
                                     const void *data, uint32_t bytes);
/* out_complete reports the submitted DMA, not the complete bank. */
int afx_sample_bank_stream_dma_poll(afx_asset_t bank, bool *out_complete);
int afx_sample_bank_stream_finish(afx_asset_t bank);
/* Makes the table of asset handles big enough for count assets at once
 * (a power of two, at least 16; 84 bytes a handle): uploads up to that
 * many live assets never grow it. It grows by itself otherwise, which moves
 * it in the program's heap and leaves the old block as a hole there. It never
 * shrinks, also not by afx_shutdown. -AFX_BAD_BOUNDS above 65535. */
int afx_asset_reserve(uint32_t count);
afx_asset_t afx_asset_upload(const void *data, uint32_t size, uint32_t align);
int afx_asset_free(afx_asset_t asset);
/* Frees asset now, or once nothing uses it: a flow when its last instance has
 * been recycled, a bank when the last flow that retains it is freed. The
 * program gives the handle up either way: activating a released flow, or
 * uploading a flow against a released bank, is refused. The assets of a scene
 * go with the scene (afx_scene_release in <aicaflow/scene.h>): this call and
 * afx_asset_free() refuse them with -AFX_ASSET_REFERENCED. */
int afx_asset_release(afx_asset_t asset);
uint32_t afx_asset_addr(afx_asset_t asset);
uint32_t afx_asset_size(afx_asset_t asset);
int afx_asset_work(afx_asset_t asset, afx_work_profile_t *out_profile);
/* Whether a song loops (<aicaflow/song.h>): true, with the order position it
 * goes on at after its last, for a song with a loop index; false for a song
 * that ends and for a flow. A looping instance never ends by itself; stop it. */
bool afx_asset_loops(afx_asset_t asset, uint32_t *out_loop_position);

/* Stage 3 lifecycle API. Commands are nonblocking: a zero result means queued.
 * The firmware reports every change of state back by interrupt, and AICAflow's
 * event thread takes it: afx_instance_status() then shows it. An instance that
 * ends (DONE or ERROR, including after STOP) is recycled by that thread: its
 * channels and slot are freed, its handle becomes stale, and the end callback
 * (afx_set_end_callback) reports it. The program never polls.
 * STOP and PAUSE never wait for an earlier command: they are queued behind it,
 * and the ARM7 takes commands in order. Asking again queues nothing, so a
 * program may repeat STOP until the handle is stale; PAUSE after STOP returns
 * AFX_BUSY. When the command ring is full they are held back, sent with the
 * next report or before the next command, and still return 0.
 * A STOP gives the instance's channels back at once, and so does an instance
 * that ends: an activation right after it can have them.
 * PATCH/gain/tempo/lane commands may follow ACTIVATE immediately; queue order
 * applies them before the first authored deadline. A PATCH on a channel before
 * its first NOTE holds: that NOTE keeps the patched words instead of its
 * template's. */
/* A refusal changes nothing, and most refusals pass as instances end or the
 * ARM7 takes commands: retry them on a later frame.
 *   AFX_IPC_FULL       the command ring is full until the ARM7's next pass.
 *   AFX_NO_FLOW_SLOTS  all instance slots, or the channel-map space, are in
 *                      use; a stopped instance keeps its map until recycled.
 *   AFX_NO_CHANNELS    not enough free channels.
 *   AFX_NO_AICA_RAM    no room for a song's runtime block.
 *   AFX_BUSY           an upload holds the driver lock.
 * AFX_INVALID_HANDLE (a stale or released flow) and AFX_BAD_SAMPLE (its bank
 * is gone) do not pass. afx_instance_replace refuses the same way. */
int afx_instance_activate(afx_asset_t flow_asset, afx_instance_t *out_instance);
/* Stops old and activates flow in its place, which may take old's channels.
 * A refusal leaves old as it was. old may have ended, be stopping or be stale,
 * or be zero; then this only activates. */
int afx_instance_replace(afx_instance_t old, afx_asset_t flow_asset, afx_instance_t *out_instance);
/* Absolute AICA timer tick scheduled by activation; zero is an invalid/stale handle. */
uint32_t afx_instance_start_tick(afx_instance_t instance);
int afx_instance_stop(afx_instance_t instance);
int afx_instance_pause(afx_instance_t instance);
/* SH-4 has reconstructed complete unscaled channel words from a checkpoint.
 * Sample addresses are bank-relative; ARM7 resolves them and optionally re-keys voices. Position
 * is image-relative; staging remains host-owned until ARM acknowledges it. */
int afx_instance_rebuild(afx_instance_t instance, const afx_restore_channel_t *states,
                         uint32_t state_count, uint32_t stream_position,
                         uint32_t remaining_wait, uint32_t next_deadline, bool run);
/* Restore the latest AFC checkpoint at or before tick and resume. Requires a
 * paused instance. No AFX replay occurs between checkpoints. */
int afx_instance_seek(afx_instance_t instance, uint32_t tick);
/* As above; on success, optionally return the authored tick actually selected. */
int afx_instance_seek_checkpoint(afx_instance_t instance, uint32_t tick, uint32_t *out_tick);
/* Writes selected low register words to one mapped running/parked channel. The
 * values array contains popcount(mask) words in ascending field order.
 * CONTROL and SAMPLE_LOW are forbidden; use NOTE/KEYOFF for voice lifecycle.
 */
int afx_instance_patch(afx_instance_t instance, uint8_t local_channel,
                       uint32_t mask, const uint16_t *values);
/* Updates the effective gain for all current and future voices in one instance.
 * Gain is linear 0..255 and is composed with optional lane gain. */
int afx_instance_gain(afx_instance_t instance, uint8_t gain);
/* Moves the instance's gain to `gain` in a straight line over `ticks`
 * hardware timer ticks (44 samples each, a little under a millisecond),
 * starting from the gain it has when the ARM7 takes the command. The ARM7
 * steps it on its own clock: the program says this once and sends nothing
 * while it runs. Voices that start meanwhile start at the gain reached.
 * Zero ticks sets the gain at once, as afx_instance_gain does. A later
 * afx_instance_gain or ramp on the instance replaces one under way, and a
 * ramp ends with its instance.
 *   AFX_BAD_COMMAND  more than 65535 ticks.
 *   AFX_BUSY         16 other instances are ramping (AFX_MAX_GAIN_RAMPS);
 *                    it passes when one of them has arrived. */
int afx_instance_gain_ramp(afx_instance_t instance, uint8_t gain, uint32_t ticks);
/* Sets the speed of one whole flow. 256 is authored tempo; accepted range is
 * 16..4096 (1/16x..16x). ARM7 keeps fractional ticks across authored waits. */
int afx_instance_tempo(afx_instance_t instance, uint16_t scale_q8_8);
/* Applies one persistent modifier to selected lanes. first_lane plus a set bit
 * in mask identifies a value in values[0..31]; callers coalesce changed lanes.
 * Gain and DSP-send values are linear 0..255; pan is a signed AICA pan offset;
 * pitch is signed and multiplies a voice's pitch by 1 + value / 256;
 * a nonzero mute value releases current voices and suppresses later note-ons. */
int afx_instance_lanes_set(afx_instance_t instance, uint32_t modifier,
                           uint8_t first_lane, uint32_t mask, const uint8_t values[32]);
/* The one AICA DSP program belongs to the loaded scene, never to a flow.
 * Build a runtime image with <aicaflow/dsp.h>; this operation prepares,
 * validates and uploads it under the host lock. Replacement stops the old
 * scene before allocating the new ring; allocation failure leaves DSP off.
 * Scene teardown disables it before freeing the ring, which keeps its
 * contents: a later scene's ring is initialized when that scene is enabled.
 *
 * SH4 owns the shared AICA asset arena. Programs with no MRD/MWT instructions
 * allocate no delay RAM. Programs with delay RAM allocate 128 KiB by default;
 * install the scene before loading assets to avoid fragmentation. A loaded
 * AFS scene's ring entry (<aicaflow/scene.h>) is used instead of an
 * allocation when it is large enough. A timeout
 * keeps the ring allocated: retry disable or shut down before reusing it. */
int afx_dsp_scene_program(const void *program, uint32_t bytes);
/* As afx_dsp_scene_program(), but selects the AICA delay-ring RBL value
 * (0..3: 8/16/32/64 Kiwords). A no-memory program automatically reserves
 * zero bytes regardless of rbl. Rings require a contiguous 2 KiB-aligned block. */
int afx_dsp_scene_program_ring(const void *program, uint32_t bytes, uint8_t rbl);
/* Gates the current scene program’s stereo returns without replacing its state. */
int afx_dsp_scene_returns(bool enabled);
/* Rewrites COEF[index] of the installed scene program in place. Nothing else
 * changes: the delay ring and TEMP keep their contents, so a level or a
 * matrix entry can follow the program without a new install. index and value
 * are afx_dsp_program_coefficient()'s: 0..127, low three bits clear. Several
 * calls are not applied together; the DSP may run a sample between them.
 * The value is not kept: a later install writes its own image's coefficients.
 * No builder's limit applies here, so a feedback coefficient is the caller's
 * to keep stable. Returns -AFX_BUSY while no program is installed. */
int afx_dsp_scene_coefficient(uint8_t index, int16_t value);
int afx_dsp_scene_disable(void);
/* The instance's last reported status; no AICA access. state, sequence and
 * result are as the firmware last reported them; position, next_deadline and
 * detail are those of its last loop, pause, end or refused command, and zero
 * before any: a report that an instance runs is taken without them. Use
 * afx_instance_refresh for current ones. Returns -AFX_STALE_GENERATION once
 * the instance has ended and been recycled. */
int afx_instance_status(afx_instance_t instance, afx_instance_status_t *out_status);
/* Reads one instance's observation from AICA RAM now, including the position
 * of a RUNNING instance. */
int afx_instance_refresh(afx_instance_t instance);
/* Called once for each instance that ended, after its channels and slot are
 * free, with the status it ended with (DONE or ERROR; result says why). It
 * runs on AICAflow's event thread with no AICAflow lock held, so it may start
 * another instance. While it runs, no other report is taken: it must not wait
 * for anything that itself waits for an instance to end, such as a lock the
 * program holds while it does. A program that shares state with it is safest
 * handing the report over (a queue, a flag) instead of locking. NULL removes it. */
typedef void (*afx_end_callback_t)(afx_instance_t instance, const afx_instance_status_t *status, void *user);
void afx_set_end_callback(afx_end_callback_t callback, void *user);
/* Called once for each loop a song takes (its order wrapping to the loop
 * index), with its status then: position is AFX_SONG_POSITION of the newest
 * section and next_deadline the hardware tick of the join. Same thread and
 * rules as the end callback; loops are reported before ends. NULL removes it. */
typedef void (*afx_loop_callback_t)(afx_instance_t instance, const afx_instance_status_t *status, void *user);
void afx_set_loop_callback(afx_loop_callback_t callback, void *user);

uint32_t afx_status_heartbeat(void);
uint32_t afx_status_timer_ticks(void);
/* Largest executor lateness, in AICA timer ticks, since this firmware boot. */
uint32_t afx_status_max_lateness(void);

#ifdef __cplusplus
}
#endif

#endif /* AICAFLOW_HOST_H */
