# Changelog

## Unreleased

Changes since 0.2.0-rc1. The entries up to 2026-10-09 were reconstructed from
the commit history.

### Added

- `afx_instance_gain_ramp()`, firmware ABI 18: an instance's gain moves to a
  target in a straight line over a number of hardware ticks, and the ARM7
  steps it on its own clock, so a fade is one two-word command and no SH-4
  work while it runs. INSTANCE_GAIN's value carries the ticks above the gain
  (`AFX_GAIN_RAMP_VALUE`); zero ticks is the gain at once, as before. The
  voice stays keyed on, so the gain can rise again, and a later gain or ramp
  takes over from the gain reached. The firmware steps 16 ramps at a time
  (`AFX_MAX_GAIN_RAMPS`, 12 bytes each, 616 bytes of code); the SH-4 refuses
  a 17th with `AFX_BUSY`. On a console on 1 January 2027, a game's engine
  loop faded over 67 ticks fell in a straight line to silence in about
  72 ms (level in 10 ms windows: 91, 81, 68, 58, 43, 31, 11, 1, 0 % of the
  level before); 22 ramps a match took about 10 µs a call, and the ARM7's
  largest lateness and its main loop's passes a tick were the same with and
  without ramps. Checked on the host (`driver/tests/test_arm7.py`,
  `test_bank.c`, `driver/host/tests/test_host.c`).
- Bank slots that empty and fill again while their flow plays, firmware
  ABI 17: `afx_flow_bank_unbind()` and `afx_flow_bank_bind()`, and
  `afx_flow_upload()` with `NULL` for slots 1–3. A NOTE whose slot is empty
  is skipped and the flow goes on (`AFX_EMPTY_SLOT`; ABI 16 ended the flow).
  A song bigger than AICA RAM plays as a core bank and banks that take turns
  in one slot's room: Zarathustra's Sunrise (2.5 MB of samples) as a 1.2 MB
  core and banks of 648 and 672 KB swapped at 64 s, on a console on
  21 December 2026: the second bank loaded in 134 ms (G2 DMA) and the sound
  stayed within 1 dB of the emulator. `afx_render --swap seconds:out:in`
  plays it on the host, bit for bit the same as the song unsplit, and
  `--tail` renders on past the flow's end. Checked on the host
  (`driver/tests/test_bank.c`, `test_protocol.c`, `test_arm7.py`).
- `afx_stream_write_lent()` and `afx_stream_lending()`: a stream write whose
  G2 DMA reads whole 32-byte blocks from the caller's aligned buffers, with
  no copy into the stage; a part block, or data written while other data is
  staged, is copied as `afx_stream_write()` copies it. A lent batch that
  finds the channel busy waits for it rather than being copied, so a second
  stream written in the same frame lends too. On a console on
  13 December 2026, 736 stereo PCM16 frames a 16.7 ms tick (a KOS bench, as
  a game's music writes them) took 12.6 µs a write in place of 57-59 µs.
  With a mono stream written right after the stereo one, as ADX's server
  takes its handles in turn, the two took 27 µs a tick in place of 82. In
  SA2 on AICAflow, ADX's music, voices and movie sound through it took
  12 µs a frame less to send, with the same sound, before lent batches
  waited for the channel. Checked on the host
  against `afx_stream_write()` (`driver/tests/test_stream_lent.c`).
- ADX decoding, `<aicaflow/adx.h>`: CRI ADX's header, its predictor's
  coefficients and its blocks decoded to planar PCM16, the form
  `afx_stream_write()` takes. It opens no file; the program hands blocks
  over. On the SH-4 the decoding runs in assembly (`driver/sh4/src/adx_sh4.s`)
  where the data and outputs are aligned for it, and in C otherwise, to the
  same samples. A program that opens no ADX file links none of it. Checked on
  the host (`driver/tests/test_adx.c`), assembly beside C in an SH-4
  instruction model, and on a console on 12 December 2026 with
  `make -C driver adx-check`. There the assembly gave the C's samples and
  decoded about 4.8 times as fast: 2.9 ms of CPU time per second of 44.1 kHz
  stereo (docs/adx.md).
- The splash screen as a library, `driver/splash` (`libaicaflow_splash.a`,
  `<aicaflow/splash.h>`), for any KOS program that uses AICAflow.
  `afx_splash_run()` plays it, skippable with START or A; `afx_splash_begin()`,
  `_update()`, `_draw_opaque()`, `_draw_translucent()`, `_skip()` and
  `_end()` fit it into a program's own frame loop. With `.ready` it stays up
  while another thread loads, holding the landed logo until the loading is
  done. It needs only KOS: the
  view uses KOS's XMTRX helpers, and the logo strips and the sound's bank and
  flow are committed as generated C (`make -C driver/splash assets` remakes
  them). It loads its own DSP program, bank and flow and frees them again.
  `examples/logo_splash` is now a plain KOS program that calls it; it no
  longer uses enDjinn, and the sh4zam submodule is gone. Checked on hardware:
  the same picture and sound as before, a skip fading out in 0.5 s, and the
  logo held until a loader thread was ready at 9 s.
  Called before the program starts the PVR, `afx_splash_run()` starts its own
  in the program's video mode and shuts it down again; it never changes the
  colour depth. `.background` picks the background colour (0xRRGGBB): the
  screen, the fog and what the logo fades from, with the strokes' opacity
  blended over it at run time. The default, `AFX_SPLASH_NAVY` (0x181c30), and
  the logo's solid colours are ones RGB565 holds exactly, so they show no
  dither in 16-bit modes; checked on hardware, where the old 0x141a2e
  dithered between three pixel values.
- Stream channels, `<aicaflow/stream.h>`: sample data the program produces
  while it plays, such as decoded music, speech or a movie's sound track. A
  stream holds a ring per channel in a bank of its own, played by a looping
  flow the library builds; `afx_stream_write()` stages planar PCM16 or AICA
  ADPCM (long-stream mode) and G2 DMA moves it to the rings just behind the
  play position, which the firmware's timer gives. The firmware and its ABI
  are unchanged, and a program that opens no stream links none of it.
  Checked on hardware with `make -C driver stream-check`
  (tests/check_stream.c; docs/design/stream-channel.md).
- `AFX_NO_FILE_IO` builds the library without `afx_bank_load_file()` and
  `afx_flow_seek_index_load_file()`, for a C library without `fopen()`, such
  as the Katana SDK's: such a library loads from memory only.
- `<aicaflow/pan.h>`: `afx_pan_steps()` turns a pan position into signed
  DIPAN steps by the equal-power law that libultra and most mixers use,
  without floating point; `afx_dipan_add()` moves a DIPAN value by steps. A
  straight line from position to steps pans four times too far near the
  centre (DKR's sound effects did; dRxLaX puts centred sounds one step left).
- Songs (firmware ABI 14, format API 6; `<aicaflow/song.h>`, the AFM file):
  sections played in an order with a loop index, one setup table, relocation
  set and bank slots for the whole song. A section's body ends with `NEXT`; a
  continue join goes on with the same executor and voices, a new-play join
  starts the next section on the song's second executor with voices from a
  pool while the last play rings out its tail. `FREE` gives a voice back to
  the pool early. Gain, tempo, lanes, pause and stop act on the whole song;
  each wrap of the order is reported as a loop. A song with a new-play join
  gets a runtime block per instance, so instances of one song can overlap;
  a continue-only song plays in its instance slot like a flow.
  `afx_song_validate()` plays the order through one wrap of its loop and
  checks that two executors suffice, the voices held at once (the header's
  pool) and the work of both executors in a tick. A song's status position is
  `AFX_SONG_POSITION(order position, stream offset)`, which
  `afx_instance_rebuild()` takes back; `afx_song_seek()` restarts at an order
  position. AFS scenes place songs (`AFX_SCENE_SONG`). `afx_validate` reads
  AFM files. Checked on hardware by `make -C driver song-check`: continue
  joins every 8160 ticks and new-play joins every 7160, to the tick, a
  restart while stopping, pause and resume, and every runtime block given
  back. Design: docs/design/song-sections.md.

- A scene slot filled in steps: `afx_scene_slot_stream_begin()` places an
  uploading bank at the slot's start, the existing
  `afx_sample_bank_stream_dma_begin()`, `_poll()` and `_finish()` upload it a
  chunk at a time, and `afx_scene_slot_flow()` puts the flow after it.
  `afx_scene_slot_load()` holds the lock for the whole bank's DMA (5.9 ms for
  32 KiB on the console), so other threads' calls got `AFX_BUSY`; no stream
  call held it for more than 54 µs. `afx_asset_free()` on the unfinished bank
  cancels the stream. `afx_scene_slot_flow()` also replaces an idle flow over
  the slot's bank. No firmware change; ABI 13. Checked on hardware by
  `make -C driver scenes-check`, which streams a 32 KiB phrase while instances
  activate beside each chunk.
- `afx_dsp_scene_coefficient(index, value)` rewrites one coefficient of the
  installed DSP program in place, with `afx_dsp_program_coefficient()`'s
  rules for its arguments. A level or a matrix entry can now follow the
  program without a new install, which stops the program and clears its delay
  ring. SH4 writes the register itself: no firmware change and no new
  command. Checked on the host (`driver/tests/test_bank.c`) and on a
  console on 10 December 2026, where Sonic Adventure's reverb level and its
  four QSound positions change through it while the program runs: a level
  that alternated every 128 frames showed in a recording with no dropout.

### Removed

- `LOOP` (opcode 0x16), `AFX_FLAG_LOOP` and the AFX header's `loop_tick`
  (now a reserved zero word): a song's continue join replaces them. A flow
  with them is refused. `afx_asset_loops()` now reports a song's loop index.
  The console checks' looping fixture became a long flow and two songs
  (`driver/tests/make_fixtures.py`); `loop-check` became `song-check`.

- A host backend for PCs and browsers (`driver/host`). The SH4 library and
  the firmware's executor (`driver/arm7/driver.c`, compiled natively behind
  the new `driver/arm7/aica_access.h`; the console image is unchanged) run
  on a software AICA: 64 voices (16-bit and 8-bit PCM, ADPCM, noise, loops, the envelopes, LFOs and
  filter), the DSP after MAME's and the mixer, at 44.1 kHz.
  `<aicaflow/host_audio.h>` gives the output. `libaicaflow_pc.a` uses threads;
  `libaicaflow_web.a` is built with Emscripten and runs without them.
  `driver/host/host.mk` attaches it to enDjinn's pc-enDjinn (Vulkan) and
  web-enDjinn targets, and the quickstart and dynamic SFX examples build for
  both. `afx_render` plays a flow and bank into a WAV. The console checks run
  unchanged on the host in `make check`. Design: docs/design/host-backend.md.
- AFS scene files and their loader, `<aicaflow/scene.h>`. An AFS holds the
  banks and flows of one scene with the AICA layout the authoring tool
  planned; `afx_scene_load()` allocates one block and places each entry at its
  offset, so scenes loaded and released in turn do not fragment the arena. A
  flow's bank slots bind by identity, in the scene or in parent scenes such as
  a permanent one with the core bank. `afx_scene_find()` and
  `afx_scene_entry()` give flows by name and list the entries with their
  lengths, for a Music Test. A slot entry reserves room for a bank and a flow
  that `afx_scene_slot_load()` replaces in place once its song is idle, and a
  ring entry places the DSP delay ring, which the DSP scene calls then use.
  `afx_scene_release()` frees the block once nothing plays from it; a scene's
  assets cannot be freed on their own. `afx_scene_validate()` in the format
  codec checks the layout. Format API 5; no firmware change. Checked on
  hardware with `make -C driver scenes-check` (tests/check_scenes.c): a level
  scene and its song slot loaded, played and released 8 × 3 times beside a
  permanent scene with the core bank and the DSP ring, the largest free block
  restored every time.
- Flows that play from several banks (firmware ABI 13). A flow with
  `AFX_FLAG_BANKS` takes samples from up to four banks, so a scene bank no
  longer copies the samples a core bank already holds. Bits 21–22 of a
  bank-relative sample address select the bank slot; header field 60, formerly
  `reserved1`, is now `banks_offset` and points at the identities of slots 1–3,
  and a 16-byte bank table at the end of the image gives the ARM7 their
  addresses. `afx_flow_upload(banks, count, ...)` uploads such a flow;
  `afx_file_bank_count()` and `afx_file_bank_identity()` read its list. The flow
  retains every bank, and releasing one waits for the last flow that plays from
  it. Flows without the flag, AFB and AFC files are unchanged and play as
  before. ABI 12 firmware refuses a flagged flow at activation. Format API 4;
  the AFX file version is unchanged (older validators reject the flag and
  field). The firmware image is 300 bytes larger. Checked on hardware with
  `make -C driver banks-check` (tests/check_banks.c): a setup in slot 1 reads
  back the scene bank's address, an unchanged flow beside it the core bank's.
- `afx_instance_replace(old, flow, &out)` stops one instance and activates a
  flow in its place, which may take the old instance's channels. A refusal
  (no slot, no channels, no room in the queue) leaves the old instance as it
  was. An old handle that has ended, is stopping, is stale or is zero only
  activates.
- `afx_asset_reserve()` sizes the table of asset handles at once, so a
  program that knows how many assets it holds at most never has the table
  grown under it. Growing moves the table in the program's heap and leaves
  the old block as a hole there.
- `afx_asset_release()` frees an asset at once if nothing uses it, and
  otherwise as soon as nothing does: a flow when its last instance has been
  recycled, a bank when the last flow that retains it is freed. A program no
  longer polls for `AFX_ASSET_REFERENCED` or a stale handle before freeing.
- Pitch lanes (firmware ABI 11). `AFX_LANE_PITCH` multiplies the pitch of a
  lane's voices by 1 + value / 256 (value signed), from 0.5 to about 1.5, for a
  sound that follows a game value, such as a source's distance. It applies to
  voices sounding now, their release tails included, and to later notes.
  The ARM7 main stack is now 1024 bytes on a multiple of its size, and the
  exception stacks, which nothing uses, 128 bytes each: private state had no
  room left, and now has 928 bytes.
- Looping flows. A stream may end with `LOOP target` instead of `END`
  (`AFX_OP_LOOP`, flag `AFX_FLAG_LOOP`, header field `loop_tick`): the ARM7
  continues at the target in the same tick, so a song with an intro repeats
  without a gap or drift and without the SH4's help. Validation requires the
  target to be an instruction boundary with a WAIT between it and the LOOP,
  and `loop_tick` to be the target's authored tick. Each loop is reported to
  the host: the observed state word carries the instance's loop count above
  the state (firmware ABI 9), `afx_instance_status_t` has `loops`, and
  `afx_set_loop_callback()` is called per loop, before the end callback, with
  the loop target as position (image-relative) and the hardware tick the flow
  continued at as `next_deadline`. Checked on hardware with
  `make -C driver loop-check` (tests/check_loop.c): four loops of the
  quickstart fixture, 8160 ticks apart every time. `afx_asset_loops()` tells whether a flow loops and at which
  authored tick. A looping instance never ends by itself. The firmware and the
  host library must be updated together; the AFX file version is unchanged
  (older validators reject the flag and the opcode). The authoring tools do
  not emit LOOP yet.
- Compact envelope patches: `PATCH_ENV` (0x17, channel and ENV_AD, 4 bytes)
  and `PATCH_ENV_LEVEL` (0x18, ENV_AD and MIX, 6 bytes) decode to PATCH like
  `PATCH_LEVEL`. A flow can shape a note's fade with the AICA envelope, whose
  decay rate applies at once when changed mid-note, instead of a run of level
  steps. `afx_compact_opcode()` picks the compact form for an opcode and mask.
  Format API 3; firmware ABI 10 (ABI 9 firmware rejects the opcodes).

### Changed

- `afx_stream_stop()` no longer clears the ring. It wrote the whole ring
  with zeros over G2 before it returned: 11 ms of the caller's time for a
  16384-frame PCM16 stereo ring (64 KB). After a stop, the part of the ring
  that the next start reaches before it is written plays what the ring held
  before, not silence; a stream that is written ahead of its playing, as
  `afx_stream_start()` asks, never plays it. On a console on 1 January 2027,
  a game's lesson that stops and starts a speech stream several times had
  pictures of 11 ms in the stop, 13 ms at its start; without the clear
  none of its pictures took more than 7 ms of CPU (15.7 ms before).

- `afx_instance_rebuild()`, `afx_instance_seek()`, `afx_instance_seek_checkpoint()`
  and `afx_song_seek()` are in a source of their own, `driver/sh4/src/seek.c`,
  2 KB of SH-4 code. The library's archive holds it as before. A program
  that lists the library's sources itself adds it if it calls one of them,
  and saves the 2 KB if it calls none.
- A command is as long as what it has to say, firmware ABI 16. The SH-4's
  time for a command is the G2 FIFO's draining, about half a microsecond a
  word, so it writes only the words the command has, where it wrote eight.
  STOP, PAUSE and RECYCLE are two words. `afx_instance_gain()` and
  `afx_instance_tempo()` send their value in place of a sequence, two words.
  `afx_instance_patch()` of one field is two words as well, and of more
  fields three and one for each two values: the channel and the mask share a
  word, and a PATCH carries ten values instead of eight. The firmware no
  longer requires the unused words zero. Timed on a console with
  `make -C driver commands-bench`, a command's writes with 10 µs of other
  work between two commands: eight words 5.65 µs, three 3.0, two 1.5. With
  `make -C driver api-bench` against ABI 15: `afx_instance_patch()` of one
  field 12.0 → 8.1 µs, `_gain()` 11.3 → 6.8, `_stop()` 12.6 → 8.8.
- `afx_instance_activate()` no longer walks all 64 channels to pick the
  instance's channels and to build its channel map, and it writes the map
  only when the map's place in AICA RAM doesn't hold the same entries
  already, under the command's own G2 lock; a sound that takes the channels
  of one before it gets that one's place. On a console with
  `make -C driver api-bench`: 30.2 → 22.5 µs, and 23.5 with ABI 16's
  commands beside it.
- Commands are 32 bytes instead of 64, firmware ABI 15. The SH-4 writes a
  command as eight words, which is what the G2 FIFO holds, so each public
  call that queues one costs about 4 µs less. Timed on a console with
  `make -C driver api-bench` against ABI 14: `afx_instance_activate()`
  34.2 → 29.8 µs, `_patch()` 15.8 → 12.0, `_gain()` 15.0 → 11.0, `_stop()`
  16.8 → 12.3. The ring holds 64 commands, so the queue keeps its size and
  address. The opcode, flags and reference share one word, and ACTIVATE is
  bit-packed. It is packed before the G2 lock is taken; only its start tick
  goes in under the lock, as the low 16 bits of the deadline. The ARM7
  widens them around its own clock. PATCH carries up to eight values and
  LANE_SET up to 16 lanes in one command; `afx_instance_patch()` and
  `afx_instance_lanes_set()` send two when a call needs more. The status
  block grows to 96 bytes, so the observed slots, channel maps and ARM7
  state start on 32-byte boundaries. Firmware and host move together
  (docs/specs/ipc.md).
- The SH-4's instance and asset slots are on 32 bytes, the SH-4's cache
  line. An instance slot is 128 bytes, laid out so that what every call reads
  fills its first line and the cached status its second. An asset slot is
  96 bytes, and the asset table comes from `memalign()`.
- The firmware indexes song sections with an add and a shift instead of a
  multiply, which the ARM7DI does in up to four more cycles.
- A stream reads the firmware's clock over G2 once in 64 ms, where every
  call to `afx_stream_write()`, `_space()`, `_poll()`, `_played()` and
  `_queued()` read it. In between it works the clock out from the host's
  millisecond timer: a tick is 0.9977 ms, so a clock worked out this way is
  never ahead of the firmware's and at most four ticks behind it.
  `afx_stream_played()` is as before never ahead of what has played, and now
  up to 4 ms further behind; the room to write is up to 176 samples smaller,
  and an underrun is seen up to 4 ms sooner. The timer is not taken on trust:
  each reading is checked against the timer's count since an earlier one, and
  the streams read the clock in every call, as before, until a reading has
  agreed and whenever one disagrees, as on an overclocked console. Under KOS
  this is on. A host on the shim headers turns it on with
  `AFX_HOST_STREAM_CLOCK_MS=64` (docs/design/host-backend.md), if its timer
  counts the console's real milliseconds; a PC keeps reading the clock, since
  its AICA runs with the renderer. `afx_stream_space()`, `_played()` and
  `_queued()` now also keep a transfer's interrupt off the stream while they
  run, as the other calls do. Checked on the host with the stream code on a
  scripted clock (`driver/tests/test_stream_clock.c`): 139 readings in 9 s of
  13,000 calls, a reading in each call on a timer 5 % or more off, and the
  played count never ahead on any.
- A report from the firmware costs the SH-4 fewer G2 reads: 10 instead of 16
  for an instance that started or was recycled, 13 for one that ended. The
  interrupt's thread reads only the words of the event ring that hold new
  events, one for most interrupts, where it read all four. It takes a record
  that says an instance runs, is parked or is free without its position,
  deadline and detail; a loop, a pause, an end and a refused command still
  bring them, and `afx_instance_refresh()` reads them on request. So
  `afx_instance_status()` no longer has the position an instance started at:
  it has zero there until one of those. The thread also looks only at the
  slots with news, and a new instance's slot is found, without reading each
  of the 64.
- A DSP scene's disable no longer zeroes its delay ring. The ring is freed
  as it is, and the next enable initializes its own ring as before. The
  ARM spent 40 ms clearing a 128 KiB ring word by word; on a console in
  Sonic Adventure's port each disable now takes 3.4 to 4.2 ms, and a stage
  load that changes scene about 30 ms less.
- `afx_render` takes a flow's or song's banks, one file for each bank slot
  (up to four, `AFX_FLAG_BANKS`), in any order: each fills the slot whose
  identity it carries, and a missing or extra bank is an error. A flow without
  samples takes none. It took one bank before, so it could not play a flow
  with several.
- The splash is shorter and its sound is a fanfare. The logo lands at 2.0 s
  instead of 3.6 s and holds until 3.6 s; with the sound's tail the splash
  runs about 5.5 s instead of 7.7 s. The fanfare spells the name: a bloom of
  16 voices from unison into F major over a speeding pulse train, A–C–A in
  brass, an arpeggio for "flow", and the chord with a falling boom as the
  logo lands. The landing's brass is sent softly into the DSP's resonators,
  tuned to the chord, so they ring with it. The old sounds (`pulse`, `bloom`,
  `bloom_pulse`) and the picture-following lane mode, timed to the old
  timeline, are gone, and with them `make assets`' `SPLASH_SOUND` and
  `SPLASH_FOLLOW`.
- The splash's picture starts with the chip alone. It turns in out of the fog
  and comes close until it nearly fills the screen; "AICA" comes in out of
  sight to its right at 1.35 s, and the camera pulls back to the logo, which
  lands at 2.0 s as before. "flow" fades in beside it with the landing chord,
  from 2.0 to 2.25 s. The logo drifts closer as it fades out, a skip's
  fade-out too. `tools/svg2strips.py` flattens the chip for its own closest
  zoom (`--mark-right`, `--mark-max-px-per-unit`) and writes
  `AICAFLOW_MARK_STROKES`, the chip's box and, from `--word-left`,
  `AICAFLOW_WORD_FIRST`, where "flow" starts.
- The host backend's mix leaves the chip 1 dB below unity, before the int16
  clamp. At unity, SM64's sound test clipped in 14 sounds that are clean on
  the console at the same level.
- A call that finds another thread's call holding the driver lock waits for
  it, a millisecond at a time, instead of returning `AFX_BUSY`. Only an upload
  holding the lock (bank, flow, seek index, scene, scene slot, DSP program,
  `afx_mem_upload`) still makes a call return `AFX_BUSY`, at once, so a game
  thread does not stall for the transfer. SM64 on the host backend lost a
  looping sound's STOP to `AFX_BUSY` while its audio thread was in AICAflow.
  The event thread's flag (`g_events_running`) is gone; the same rule covers it.
- STOP and PAUSE never return `AFX_BUSY` for an earlier command that is not
  yet acknowledged: they are queued behind it, as the ARM7 takes commands in
  order. Asking again queues nothing, so a program may repeat STOP until the
  handle is stale; PAUSE after STOP returns `AFX_BUSY`. A full queue holds them
  back and sends them before the next command, or when the next report
  arrives, and they still return 0.
- A stopped or ended instance gives its channels back at once: when the STOP
  is queued, or when the end is reported, not after RECYCLE. An activation
  right after a stop no longer fails with `AFX_NO_CHANNELS`. The channel map
  stays reserved until RECYCLE.
- Firmware ABI 12: a PATCH command on a channel before that channel's first
  NOTE holds for that NOTE, which keeps the patched words instead of its
  template's, as if the PATCH had come just after it. A program can activate a
  flow and set its level, pan or pitch at once; before, the first NOTE
  overwrote them (a silent engine with DIRECT 0, for one). Gain and lane
  commands were never affected. A flow's own PATCH instructions are unchanged.
  The firmware keeps one 32-bit field mask per channel: private state has 672
  bytes left. Checked on hardware with `make -C driver commands-check`
  (tests/check_commands.c), together with the STOP, channel, replace and
  release changes above: a DIRECT patched right after ACTIVATE still reads
  back 3 ticks after the channel's first NOTE, while an unpatched instance
  shows the authored word.
- Firmware ABI 8: the ARM7 reports back to the SH4 by interrupt, and the
  program no longer polls. When an instance's state, sequence or result
  changes, the firmware puts its slot in an event ring in the queue header and
  raises the AICA's main-CPU interrupt. AICAflow's event thread (a KOS
  threaded handler on `ASIC_EVT_SPU_IRQ`) reads only the slots reported,
  updates `afx_instance_status()`, recycles an instance that ended and reports
  it to the end callback (`afx_set_end_callback()`). `afx_update()` and
  `afx_instance_recycle()` are gone. `afx_init()` fails with `AFX_TIMEOUT` if
  the firmware's boot interrupt does not arrive. A RUNNING instance's position
  in `afx_instance_status()` is as of its last change; `afx_instance_refresh()`
  reads it now. The host library and `firmware/aicaflow.drv` must be updated
  together.
- Firmware ABI 7 with a new layout ID: bank-relative playback, compact
  per-instance state and DSP delay rings allocated from the asset arena. The
  host library and `firmware/aicaflow.drv` must be updated together.
- The SH4 keeps no copy of an uploaded AFX image.
- The SH4 library defaults to trusted assets (`AFX_VALIDATE_ASSETS=0`): it
  checks layout, relocations and bank binding but does not decode the stream.
  Assets must carry an authored work profile. Build with
  `AFX_VALIDATE_ASSETS=1` for full validation.
- The runtime no longer refuses work. `afx_instance_activate()` and
  `afx_bank_flow_upload()` do not return `AFX_NO_EXEC_BUDGET`; the ARM7 runs
  every due event and reports lateness. `AFX_EXECUTION_BUDGET_*` remain the
  limits authoring tools apply per flow.
- `afx_init()` clears only the control region of sound RAM, not all 2 MB.
- A flow image uploads in one call, and the command queue head is kept on the
  SH4 instead of being read back.
- Queuing a command reads the queue tail back over G2 only when the last tail
  read shows no room, so at most once per 32 commands instead of once per
  command. The firmware and ABI are unchanged.
- When firmware advertises `AFX_CAP_DSP_HOST_INIT`, the SH4 fills a DSP ring
  in blocks. Aligned sample data is uploaded by DMA directly.
- Fewer status reads per `afx_update()`.
- Host checks build with GCC as well as Clang (`make CC=gcc CXX=g++ check`).
- `make check` validates the checked-in firmware image against the headers.
- The enDjinn submodule uses an HTTPS URL, so `make dependencies` needs no
  SSH key.
- The pinned AICAforge moves work beyond one tick's limit into the next tick
  instead of failing the flow.
- The pinned AICAforge has its review fixes and `afx_n64 --sfx-adpcm`.
- The pinned AICAforge is its main at d7a0a56. It adds `afx_bank --merge
  --shared` for flows that play from shared banks, `afx_scene` for AFS scene
  files, looping songs (`afx_compile --loop-tick`), compact envelope patches,
  and thinning of recorded register traces. `afx_c_optimize_events` now sizes
  its templates by variant count, so a song with more templates than zones no
  longer overflows.
- The pinned AICAforge is its main at 1b4cf8b. `afx_n64` now sends CC 91 on
  libultra's equal-power wet curve instead of mapping it linearly onto IMXL's
  3 dB steps, which put N64 reverb sends 15–25 dB too low.

### Fixed

- The splash screen's sound no longer ends in a cut after a skip. The skip
  sent a gain each frame (31 commands, about 0.30 ms of SH-4 time in all)
  and turned the DSP off while its rings still sounded, at about a quarter
  of the whole splash's level. Now it sends one `afx_instance_gain_ramp()` over
  the first 0.35 s of the picture's half second and damps the DSP's seven
  loops, a coefficient each, so the rings die by themselves: one command
  and seven register words (about 0.035 ms), and the level when the DSP is
  turned off is 1-2 % (console, 1 January 2027, four skips).
- `afx_init()` and `afx_shutdown()` leave the sound chip silent and the DSP
  stopped. A program that quit with its DSP scene on left the outputs open
  and DC in EFREG (0x7fef); the next program's KOS `spu_init()` turned the
  master volume up over it, a bang, then noise while it cleared the ring.
  `afx_init()` itself did the same after such a program: `spu_disable()`
  turned the volume up before the outputs were turned off. All sixteen DSP
  outputs are now turned off first, and the DSP's program, coefficients,
  addresses, TEMP, MEMS and EFREG are cleared and its ring set to 0, as the
  firmware does at boot. The CD inputs stay as set.
- A stream that found the sound DMA channel taken by another stream's batch
  tried again only at its own next call. A program that feeds two streams one
  after the other each frame calls the second while the first one's transfer
  still runs, every frame, so the second's data stayed staged: playing caught
  up with its ring, which was counted as an underrun, and once its staging
  buffer was full it refused every write. In Sonic Adventure a cutscene's
  voice over the music played about its first word and then nothing. The end
  of a stream's batch now starts the batches the channel refused meanwhile,
  as the end of an upload's transfer already did. The PC backend can hold a
  transfer in flight for a test (`afx_host_dma_hold()`), and
  `driver/host/tests/test_stream.c` feeds music and then a voice that way.
- A program with stream channels linked libgcc's 64-bit division, about
  1 KB on the SH-4, which has only division steps (`div1`) and divides in a
  library routine. `<aicaflow/stream.h>` divided 64-bit numbers in two places:
  the pitch word took 64-bit operands it never needs for rates up to 88200,
  and a batch's ring offset took the byte count since the start modulo the
  ring. The pitch word now divides in 32 bits, to the same word for every
  rate from 2000 to 88200, and the offset is reduced 15 bits at a time in
  32-bit divisions, which a ring below 2^17 bytes allows. The stream module
  now needs only `__udivsi3_i4i`, which the instance code already uses.
- The channels of a stereo stream started some 0.7 ms apart on a console: the
  firmware keyed each `NOTE`'s voice on with a register write of its own, a
  NOTE's worth of ARM7 time after the one before. A recording of the right
  channel lay 31 to 34 samples (at 48 kHz) behind the left, which pulls the
  image to the left and combs a mono sum. The NOTEs of one tick now write
  their key-on bits alone and one write executes them, so a stream's channels,
  a chord's notes and the voices a resume restores start on the same sample.
  A NOTE on a voice still keyed on starts by itself, as before. ABI stays 14;
  the firmware is rebuilt. Checked on a console with three stereo streams,
  whose channels now lie on the same sample of a recording.
- The splash kept its sound's bank after a skip: `afx_splash_end()` freed
  the bank outright, which AICAflow refuses while the stopped flow still
  retains it, so its 640 bytes of sound memory were never given back. It now
  releases the bank, which goes with the flow once the flow's instance is
  recycled.
- `afx_sample_bank_stream_dma_begin()` gave up on the sound DMA channel when a
  stream's last transfer ended between its two reads of the channel's owner,
  so an upload failed on a free channel. It now waits whenever either read
  saw a stream's transfers.
- The host backend's free-running chip ran some 3% fast without a renderer:
  each access advanced it by whole microseconds and dropped the rest, so a
  program polling every sample or two counted 1033 timer ticks a second for
  the firmware's 1002. It now keeps the part of a microsecond.
- The software AICA decoded the byte behind a long-stream ADPCM loop's end
  into the predictor at each wrap; it now decodes the loop's first sample.
- `codec.c` no longer calls `memchr()`, which the Katana SDK's C library
  lacks.
- An instance slot was retired for good when its handle generation reached
  65535, so a game that starts one-shots for days (an attract loop) ran out of
  slots: about 4.2 million activations per boot, then every activation was
  refused. The generation now wraps to 1. `afx_instance_activate()` documents
  which refusals pass with time and should be retried.
- The host backend's software AICA started a one-shot sample again after it
  had ended, whenever another voice was keyed on: the end left the channel's
  KYONB set, and KYONEX started every keyed channel that was silent. The end of
  a sample without a loop now clears KYONB, as MAME's AICA does. A flow whose
  note outlives its sample (SM64's Peach letter under the song that starts with
  it) played the sample twice; the Dreamcast never did. On the SM64 sound test,
  the host now matches a console capture where it was 5–14 dB off for four
  sounds. Firmware and ABI are unchanged.
- A `NOTE` on a voice still keyed on starts the note again. The AICA ignores
  a key-on on a keyed-on voice, so the firmware left such a voice playing its
  old note with the new note's registers. It now keys the voice off first, then
  writes the note and keys it on, as MultiPCM and MIDI expect. Daytona's t03
  had 20 such notes in its B part. ABI stays 14; the firmware is rebuilt.
- A song with `AFX_FLAG_BANKS` played its slot 1 to 3 samples silent in every
  section but the last: the firmware looked for the bank table after the
  section playing instead of after the song's last stream. Found by SM64,
  whose level songs bind a level bank and the core bank.
- A call that found the driver lock held in the moment the event thread took
  or gave it back returned `AFX_BUSY` instead of waiting. The event thread
  now marks itself before it takes the lock and after it gives it back. Seen
  on the host backend, where the event thread runs in parallel: a STOP was
  refused and its instance never ended.
- Firmware: a gain change kept only four bits of the mix word's low byte, so
  it cleared the low-pass bypass and voice-off flags and cut the filter Q.
  Only the attenuation byte is scaled now.
- Firmware: a PAUSE that arrived just after a flow ended by itself overwrote
  its DONE record with an error. It is answered like STOP now.
- A stream upload chunk that is not a multiple of 32 bytes is rejected unless
  it is the bank's last. It used to be accepted and then fail as `AFX_BUSY`.
- `afx_dsp_program_pingpong()` rejects a delay of 32768 samples or more, which
  read the other line's half of the ring.
- A handle to an asset still being uploaded goes stale across
  `afx_shutdown()` and `afx_init()`.
- Changing `AFX_VALIDATE_ASSETS` rebuilds the library without `make clean`.
- The example player frees a bank whose upload it cancels while DMA is in
  flight, instead of leaking it and blocking later loads.
- Bank upload and the tuner's TCP transfers use bounded memory.
- Checkpoint generation is deterministic.
- `afx_bank_load_file()` no longer fails, and then hangs the next load, when
  another thread's AICAflow call holds the driver lock while a chunk's DMA is
  polled. The load gave up with the DMA in flight; if the lock was still busy
  when it freed the asset, the upload DMA stayed claimed, and the next load
  waited for it forever. Every step of the load now waits out a busy lock.

### Removed

- `AFX_UPLOAD_STEP_BYTES`, and the declaration of `afx_status()`, which was
  never defined.

### Known limitations

- Banks load from one thread at a time; see [Integration](docs/integration.md).

## 0.2.0-rc1 — 2026-10-05

- Bank-bound AFB/AFX playback with shared sample banks and setup templates.
- SH4 memory management, seeking, live controls and programmable DSP scenes.
- ARM7 firmware included for builds without an ARM7 toolchain.
- Pinned AICAforge toolchain for example asset generation.
- Quickstart, DSP, dynamic-SFX and classical music examples; persistent BBA tuner.
- Correct first-build download dependencies for parallel music-player builds.
- Correct the shared player's frame-test header path.
- Approximately +4 dB authored music levels with matching performance profiles.
- Correct MADRS register indexing in DSP delay, multitap and room prefabs.
- Calculate tuner playback duration from AFX instructions so region seeking works.
- Correct dynamic-SFX pan encoding, filter resonance and live cutoff control.
- Nine hardware-auditioned DSP examples using one resident sample bank.

### Known issues

- Extended tuner testing encountered one unreproduced `BAD_SAMPLE` upload and
  two network/HDMI outages. Causes remain unconfirmed; see the release checks.
- DSP prefabs outside the listener's nine selected effects are experimental;
  pitch-shift and harmonizer musical ratios are not calibrated.

### Migration from the combined repository

- Run `make dependencies` before building examples. Do not initialize submodules recursively.
- Replace `make compiler` with `make authoring`, or build AICAforge separately.
- Replace `make authoring-check` with `make -C dependencies/AICAforge check`.
- `make check` tests the runtime; `make compatibility-check` also tests tool output.
- Default authoring executables are in `dependencies/AICAforge/build/`, not `build/`.
  Set `AICAFORGE_BIN` to use an external build.
- Change custom include/source paths from `format/` to `driver/format/`.
- The unused `afx_dsp_program` exporter is removed. Construct DSP programs with
  `<aicaflow/dsp.h>` and install them with `afx_dsp_scene_program()`.
- Custom DSP programs must use `afx_dsp_program_address(program, masa, offset)`
  directly; do not double `masa`. All 64 MADRS registers are addressable.

Since `repo-split-v1`, runtime C API signatures, firmware IPC ABI 6 and file
versions AFB 1 / AFX 7 / AFC 1 / AFI 1 are unchanged. Existing runtime assets
remain compatible. Build commands and repository paths are breaking changes.

See [release verification](docs/release-check.md) for candidate test status.
