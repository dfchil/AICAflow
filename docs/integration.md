# SH4 integration

[Documentation](README.md)

There is one runtime path: load a sample bank, bind a control flow, then create
instances. The driver library does not depend on enDjinn. Link
`driver/sh4/libaicaflow_host.a`, add `driver/include` and `driver/sh4/include`
to the include path, and provide the checked-in firmware.

Include `<aicaflow/host.h>` and `<aicaflow/bank.h>`, embed
`firmware/aicaflow.drv`, then initialize AICAflow once:

```c
alignas(32) static const unsigned char firmware[] = {
#embed "firmware/aicaflow.drv"
};

int result = afx_init(firmware, sizeof(firmware));
/* Check result before loading or activating assets. */
```

Load one AFB into an `afx_bank_t`, upload an AFX bound to that bank, then
activate the resulting flow. AICAflow takes the firmware's status reports by
itself and frees instances that end. The complete checked-in [quickstart](../examples/quickstart/code/main.c)
demonstrates memory inputs and completion waits; these are the corresponding
application steps:

1. Initialize once. Startup/shutdown require other host calls to be quiescent.
   `afx_init()` takes the AICA's interrupt (KOS event `ASIC_EVT_SPU_IRQ`) for
   the firmware's status reports, so the program must not hook it, and fails
   with `AFX_TIMEOUT` if the interrupt does not arrive (an emulator without it).
2. If using delay-memory DSP, choose/install its ring before filling the arena.
3. Load AFB with `afx_bank_load_file()` or `afx_bank_load_memory()` into a
   zero-initialized `afx_bank_t`.
4. Read the AFX bytes and call `afx_bank_flow_upload()` against that bank.
   Attach an optional AFC with `afx_flow_seek_index_load_file()` **before**
   activating; an active referenced flow cannot replace its seek index.
5. Activate with `afx_instance_activate()`. Apply player gain/tempo and other
   live controls using the returned instance handle.
6. The firmware reports every change of state by interrupt, and AICAflow's
   event thread takes it; `afx_instance_status()` shows it, without reading
   AICA RAM. A zero return from a lifecycle call means queued, not "ARM7
   finished": the result arrives later in the status.
7. An instance that ends, by itself or after `afx_instance_stop()`, is
   recycled by that thread: its slot is freed and its handle goes stale. Its
   channels are free sooner, as soon as the STOP is queued or the end is
   reported, so an activation right after a stop can have them;
   `afx_instance_replace()` stops one instance and activates a flow in its
   place, or, if it cannot, leaves the old one playing. STOP and PAUSE never
   return `AFX_BUSY` for an earlier command: the program need not retry them.
   A call that finds another thread's AICAflow call holding the driver lock
   waits for it; only while an upload (a bank, flow, scene or slot load, a
   DSP program) holds the lock does a call return `AFX_BUSY`, at once, having
   changed nothing. A game that uploads on one thread and plays on another
   retries those calls on its next frame. An activation can also be refused
   for a moment: `AFX_IPC_FULL` until the ARM7 takes commands,
   `AFX_NO_FLOW_SLOTS` while slots or channel-map space are taken (a stopped
   instance keeps its map until it is recycled), and `AFX_NO_CHANNELS`. Treat
   them like `AFX_BUSY`, or a sound that should play stays silent; the list
   is beside `afx_instance_activate()` in `<aicaflow/host.h>`.
   `afx_set_end_callback()` reports each one with the status it ended
   with, from the event thread. The callback must not wait for a lock that the
   program holds while waiting for an instance to end: the event thread would
   stop. Hand the report to the program's own thread instead, as DKR does with a
   small queue. Once the handle is stale, its flow can be freed and its bank
   released; `afx_asset_release()` frees them as soon as nothing uses them,
   without waiting.

Integer APIs generally return zero on success and a negative `afx_result_t`
on failure. Handle/address getters use zero for invalid results. Do not spin
through allocation/queue failures: check memory, pending lifecycle
state and the observed ARM7 result. Preserve successfully
created handles until their normal cleanup has completed, including on partial
startup failure. `afx_shutdown()` requires flows, instances and banks released.

Load banks from one thread at a time. Other threads may make other AICAflow
calls while `afx_bank_load_file()` runs; it waits out the driver lock they take.

## AFX validation

The SH4 library defaults to trusted assets (`AFX_VALIDATE_ASSETS=0`): it checks
file layout, offsets, relocations, lanes and bank binding, but
does not decode the event stream or recompute its work profile. Assets must be
validated offline and contain a nonzero authored work profile. Missing profiles
are rejected with `AFX_BAD_FORMAT`; they are not treated as zero work.

For untrusted assets or development, enable full stream validation and work-profile
verification. Rebuild the library when changing modes, then relink applications:

```sh
make -C driver/sh4 clean
make -C driver/sh4 AFX_VALIDATE_ASSETS=1
```

Use `AFX_VALIDATE_ASSETS=0` to return to trusted mode. Full validation also supports
older assets without an authored profile by calculating it during loading.

## Omitting KOS sound and its embedded firmware

For an AICAflow-only application, bypass KOS sound startup and shutdown by
adding this C file to the application's compiled sources:

```c
/* no_kos_audio.c */
int __wrap_snd_init(void) { return 0; }
void __wrap_snd_shutdown(void) {}
```

Pass these options to the final `kos-cc` link:

```sh
-Wl,--wrap=snd_init,--wrap=snd_shutdown,--gc-sections
```

For enDjinn builds, add them through `ENJ_LDFLAGS`. Other makefiles may use
`LDFLAGS`; confirm that the options appear in the final link command. Link the
wrapper object directly with the application objects. KOS must be built with
function/data sections so unused sound code and firmware can be discarded.

This wraps only `snd_init()` and `snd_shutdown()`, not every `snd_*` API.
Do not use KOS SFX/stream playback or enDjinn sound helpers in this configuration;
they require the bypassed subsystem and can pull its code back into the link.
Keep KOS's low-level SPU/G2/DMA support, which AICAflow uses, and retain the
normal `afx_init()`/`afx_shutdown()` lifecycle with AICAflow's own firmware.

Check the unstripped executable:

```sh
sh-elf-nm -S app.elf | grep -E 'snd_(init|shutdown|mem_|stream_drv_data)'
sh-elf-size app.elf
```

The two wrapper symbols should remain, but the original sound functions and
`snd_stream_drv_data` should be absent. The latter is KOS's embedded AICA
firmware. Symbol names may have leading underscores.

In an `-O2` music-player comparison, this removed 4,704 bytes of linked
sections, including 3,344 bytes of KOS firmware. Linker alignment reduced the
actual SH4 RAM saving to 3,520 bytes. Savings depend on the application and
KOS build. This configuration was link-tested, not hardware-tested.

## Shared banks and live controls

An uploaded flow retains its banks; an instance retains its flow. Several
different or concurrent flows can share a bank. A flow with `AFX_FLAG_BANKS`
plays from up to four: upload it with `afx_flow_upload(banks, count, ...)`,
where `banks[i]` is the bank of slot `i` and `count` is
`afx_file_bank_count()` of the file. A level song can then take its
instruments from a resident core bank and the rest from a scene bank, with no
sample in both. A scene transition should stop old instances and wait for their handles to
go stale before freeing their flows/bank. Shared banks can stay resident across scene changes. The application
controls residency; the driver has no automatic sample cache.

A flow's slots 1–3 may also change while it plays, so a song whose samples do
not fit AICA RAM at once can bring in its later instruments when the earlier
ones are done. `afx_flow_upload()` takes `NULL` for any slot but 0;
`afx_flow_bank_bind(flow, slot, bank)` fills an empty slot (the bank must have
the identity the file names, and hold every byte the flow reads from that
slot), and `afx_flow_bank_unbind(flow, slot)` empties one and drops the
flow's reference. A note from an empty slot is not played and the flow goes
on (`AFX_EMPTY_SLOT`, ABI 17). Voices that already play from a bank keep
reading it, so free or overwrite a bank only after its last voice has ended;
seeking needs every slot filled. Binding the first of two turn-taking banks
after the flow is uploaded puts it last in AICA RAM, so the bank that follows
it may be bigger: its room joins the free space after it. `afx_render
--swap seconds:out:in` plays such a swap in the emulator; the
[sunrise example](../examples/sunrise_player/README.md) does it on hardware.

`afx_instance_patch()` addresses a **local channel**, not a physical AICA
channel. Its mask and values are the existing register fields in ascending
field order. Pitch, mix, envelope, pan/filter, LFO and DSP send can be changed
while a voice is running/parked. Host-built SFX protect their immutable sample
binding and reject sample-address/loop changes and raw seek/rebuild. Use a
new bound flow when replacing that sample.

`afx_instance_gain()` sets an instance's gain at once.
`afx_instance_gain_ramp(instance, gain, ticks)` moves it there in a straight
line over `ticks` hardware ticks (44 samples each, a little under a
millisecond): the program says it once and the ARM7 steps the gain on its own
clock, so a fade costs the game one call and no thread. The voice stays keyed
on, so the gain can rise again, and a later gain or ramp takes over from the
gain reached. Sixteen instances can ramp at a time; one more is refused with
`AFX_BUSY`. Use it for a course that is known when it starts, such as a fade
out; a value that follows the game's state from frame to frame is a plain
gain or PATCH each time it changes.

Runtime lane modifiers are persistent SH4-controlled grouping modifiers
(gain/mute/pan/send/pitch) on authored lane maps. These are distinct from ordinary
timed PATCH operations in the control stream.

### Pan positions

The AICA pans a voice with DIPAN, which turns one side down in 3 dB steps:
bits 0–3 hold the steps (0–15), and bit 4 is set for the left. A game's pan
is usually a position, such as 0–127 with 64 in the centre, and other engines
(libultra, most mixers) turn it into levels by the equal-power law. Mapping
the position to steps in a straight line pans much too far near the centre:
position 80 of 127 is one step by the equal-power law, but four on a straight
line.

`<aicaflow/pan.h>` (in `driver/include`) does the conversion without floating
point:

- `afx_pan_steps(position, range)` gives the equal-power level difference of a
  position from 0 (left) to `range` (right) as signed steps, −15 to 15.
- `afx_dipan_add(dipan, steps)` moves a DIPAN value by steps, clamped at 15
  either way. It keeps the bits above the low five, so it works on a whole
  DISDL/DIPAN register word. `afx_dipan_steps()` reads a DIPAN value as
  signed steps.

An `AFX_LANE_PAN` value is such a signed step count, which the firmware adds
to each voice's authored pan, so a game's position can pan a lane directly:

```c
#include <aicaflow/pan.h>

uint8_t values[32] = {(uint8_t)afx_pan_steps(position, 127)};
afx_instance_lanes_set(instance, AFX_LANE_PAN, lane, 1u, values);
```

The functions are inline in the header, and `make check` tests them against
the floating-point formula (`driver/tests/test_pan.c`).

## Scenes

An AFS scene file (see [Runtime asset formats](../driver/format/docs/assets.md#afs--scene))
holds the banks and flows of one scene with a layout the authoring tool
planned. `afx_scene_load(data, size, parents, count, &scene)` in
`<aicaflow/scene.h>` allocates one block of the scene's size and places every
bank and flow at its offset, banks by DMA. A flow's bank slots take the banks
with their identities in the scene, or else in the parents, typically a
permanent scene that holds the core bank. A failure loads nothing.

```c
afx_scene_t core, level;
afx_asset_t song;
afx_scene_load(core_afs, core_bytes, NULL, 0, &core);
afx_scene_load(level_afs, level_bytes, &core, 1, &level);
afx_scene_find(level, "theme", &song); /* a flow, by name */
```

`afx_scene_entry(scene, i, &info)` lists the entries with their names, kinds,
addresses and, for flows, the authored length and whether they loop: enough
for a Music Test row. A **slot** is a range reserved for content loaded later:
`afx_scene_slot_load(scene, "song", bank, bank_bytes, flow, flow_bytes, &asset)`
puts a bank and a flow there, never through the free list. What the slot held
must be idle, by the rule `afx_asset_release()` frees by; otherwise the call
returns `AFX_ASSET_REFERENCED` and the slot keeps it. A per-level song sized
for the largest one no longer fragments the arena.

`afx_scene_slot_load()` holds AICAflow's lock while the whole bank goes over by
DMA, about 6 ms for 32 KiB, and other threads' calls get `AFX_BUSY` meanwhile.
A game that fills a slot during play, such as an announcer slot taking one
phrase after another, fills it in steps instead, each step a short call:

```c
afx_asset_t bank, flow;
afx_scene_slot_stream_begin(scene, "announcer", payload_bytes, bank_id, &bank);
/* For each chunk, a multiple of 32 bytes except the last, from a 32-byte
 * aligned buffer: */
afx_sample_bank_stream_dma_begin(bank, offset, chunk, chunk_bytes);
/* ... once per frame, until complete: */
afx_sample_bank_stream_dma_poll(bank, &complete);
afx_sample_bank_stream_finish(bank);
afx_scene_slot_flow(scene, "announcer", afx, afx_bytes, &flow);
```

`payload_bytes` and `bank_id` are the AFB file's payload length and identity
(header fields 20, 8 and 12), and the chunks are its payload. The begin call
empties the slot by the same idle rule, and `afx_scene_slot_flow()` places the
flow after the finished bank. A step that returns `AFX_BUSY` changed nothing
and can be tried again on the next frame. `afx_asset_free(bank)` before the
bank is finished cancels the stream and leaves the slot empty. On the console
no stream call held the lock for more than 54 µs, and instances activated
beside every chunk's DMA (`make -C driver scenes-check`).

`afx_scene_release(scene)` gives a scene up. Its flows and banks are released
as by `afx_asset_release()`, and the block is freed once no instance plays its
flows and no flow of another scene binds its banks. Until then a scene's
assets belong to it: `afx_asset_free()` and `afx_asset_release()` refuse them.
A scene's **ring** entry is the DSP ring the DSP scene calls use while the
scene is loaded and the ring is large enough; such a scene cannot be released
until the DSP is disabled. Plain bank and flow uploads keep working beside
scenes.

## Songs

A song (`<aicaflow/song.h>`, an AFM file) is sections played in an order.
`afx_song_load(banks, count, afm, size, &song)` loads it like a flow, and its
instances play through the instance API. A section ends its body with `NEXT`:
a continue join goes on with the same executor and voices, as a loop does,
and a new-play join starts the next section on the song's second executor with
voices of its own while the last one plays its tail (its key-offs and
releases). At the end of the order the song goes on at its loop index: it
never ends by itself, so the end callback does not see it until
`afx_instance_stop()`. Each such wrap is reported like other news, and
`afx_set_loop_callback()` is called for it; `afx_instance_status()` counts them
in `loops`, and `afx_asset_loops()` gives the loop index.

A song with a new-play join plays from a pool of voices that activation takes
(the AFM header says how many) and from a runtime block that each instance
gets in AICA RAM; any number of instances of one song may play at once. Its
status position is `AFX_SONG_POSITION(order position, stream offset)`, and
`afx_instance_rebuild()` resumes a paused song at such a position: pause, read
the status, rebuild at its position. `afx_song_seek()` restarts a paused song
at an order position. A song has no AFC, so `afx_instance_seek()` refuses it.
A scene places a song entry (`AFX_SCENE_SONG`) as it places a flow.

## Streams

A stream (`<aicaflow/stream.h>`) plays sample data that the program produces
while it plays: decoded music, speech, a movie's sound track. It needs no
asset. `afx_stream_open()` allocates one ring per channel in AICA RAM, up to
`AFX_STREAM_MAX_CHANNELS`, and the flow that plays them. The data is PCM16 or
AICA ADPCM, planar, at 2,000 to 88,200 Hz. At most `AFX_STREAM_MAX_OPEN`
streams are open at once, and each channel takes one AICA voice.

```c
#include <aicaflow/stream.h>

afx_stream_t *stream;
afx_stream_open(&(afx_stream_config_t){.channels = 2, .rate_hz = 44100,
                                       .format = AFX_STREAM_PCM16}, &stream);

/* Write ahead, then start; what is not written yet plays as silence. */
const void *const channels[2] = {left, right}; /* one int16_t buffer each */
afx_stream_write(stream, channels, frames);    /* returns the frames it took */
afx_stream_start(stream);

/* Once a frame: write as much as afx_stream_space() allows, or, when there is
 * nothing to write, let staged data drain: */
afx_stream_poll(stream);

/* At the end of the data: */
afx_stream_flush(stream);   /* pads the last frames to a whole block */
/* ... once afx_stream_queued() is 0: */
afx_stream_close(stream);
```

`afx_stream_write()` copies the data into staging buffers, and G2 DMA moves
it to the rings just behind the play position. A program that keeps its own
32-byte-aligned ring of decoded data can save that copy with
`afx_stream_write_lent()`: the DMA then reads whole blocks from the program's
buffers, which it must leave as they are while `afx_stream_lending()` returns
nonzero. The play position comes from
the firmware's timer, so it does not drift from the AICA's sample clock.
`afx_stream_space()`, `_write()`, `_poll()`, `_flush()`, `_played()`,
`_queued()` and `_underruns()` take no lock and do not sleep, so a vertical
blank handler may call them. Make the calls for one stream from one context
at a time.

If playing catches up with the written data, the ring repeats old data until
new data arrives, and `afx_stream_underruns()` counts it. `afx_stream_stop()`
discards what was written, and the next start plays from the beginning.
`afx_stream_gain()` and `afx_stream_pan()` set the level and the panning, and
`afx_stream_instance()` gives the playing instance for the `afx_instance_*`
calls.

Streams and bank uploads share the sound DMA channel.
`afx_sample_bank_stream_dma_begin()` waits for a stream's transfers to end, so
it can take a few milliseconds while a stream plays. A program that never
calls `afx_stream_open()` links none of the stream code.
[ADX decoding](adx.md) decodes CRI ADX to a stream's PCM16, and the
[stream design note](design/stream-channel.md) describes how it works and
what was checked on a console.

## A C library without files

Compile the SH4 library with `-DAFX_NO_FILE_IO` for a C library without
`fopen()` and `fread()`, such as the Katana SDK's. Such a library has no
`afx_bank_load_file()` and no `afx_flow_seek_index_load_file()`, and loads
from memory only: read the files yourself and pass them to
`afx_bank_load_memory()` and `afx_flow_seek_index_load_memory()`. The two
functions stay declared in `<aicaflow/bank.h>`, so a call to one fails at link
time.

When the library is built with its own makefile, pass the option in
`CFLAGS`, with the makefile's default options. A changed `CFLAGS` does not
rebuild objects already built, so start from a clean `build/`:

```sh
make -C driver/sh4 clean
make -C driver/sh4 CFLAGS="-O2 -g -Wall -Wextra -Werror -std=gnu11 -DAFX_NO_FILE_IO"
```

A program that compiles the library's sources into its own build defines it
there.

## Seek, DSP and player metadata

Seeking requires a matching AFC and a paused music instance. SH4 selects the
checkpoint at or before the requested tick and submits its state with REBUILD;
ARM7 resolves sample addresses. No between-checkpoint replay occurs.
`afx_instance_seek_checkpoint` also returns the selected tick for player clocks.
The checkpoint table
stays on SH4; only prepared state uses temporary AICA staging. This is not a
sample-phase/DSP-buffer snapshot.

One DSP program belongs to the loaded scene. AFX register words choose channel
sends; the application installs/gates the DSP program and sets instance tempo.
The runtime does not read authoring profiles or infer a preset or tempo from
an AFX filename. See [AICAforge authoring](https://github.com/dfchil/AICAforge/blob/main/docs/authoring.md)
for generating application metadata.

For host-backed file playback, map the asset directory as `/pc` with `-m`.
Keep the host server running and disable computer sleep while playback uses it.

See [lifetime.md](lifetime.md) for the ownership rules and
[Runtime asset formats](../driver/format/docs/assets.md) for the asset contract. See
[Runtime ABI](specs/runtime.md) for the SH-4/ARM7 boundary.
