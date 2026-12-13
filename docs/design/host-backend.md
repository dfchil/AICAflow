# Host backend design: AICAflow on PC and in the browser

Status: built on 2026-11-13, executor native since the same day; [As built](#as-built) lists where it differs
from the proposal. Daniel asked for an AICAflow backend for
enDjinn's pc (Vulkan) and web targets, so that the PC builds of DKR, SM64 and
the examples play the same AFB, AFX and AFS files as the console.

## What the host must do

On the Dreamcast, three parts make a sound:

1. The SH4 library (`driver/sh4`) loads assets into AICA RAM and queues
   commands.
2. The ARM7 firmware (`firmware/aicaflow.drv`) runs the flows and writes the
   AICA's channel registers.
3. The AICA plays 64 voices and runs its DSP.

The host backend keeps parts 1 and 2 unchanged and replaces part 3 with a
software AICA. Programs call the same API and get the same timing, the same
command results and the same register writes as on hardware.

## Decisions

### The firmware's executor is compiled natively

The host runs the firmware's own C source, `driver/arm7/driver.c`, compiled
for the host. The ARM7 image is not interpreted; that costs about four times
as much and needs an ARM CPU model. `driver/arm7/aica_access.h` names every
way the executor reaches the chip: AICA RAM by address (`AICA_RAM`), register
writes (`AICA_REG_WRITE`, `AICA_CHANNEL`), the linker's layout symbols and
the main loop. Its defaults are the ARM7's, and the console image built from
the changed source is byte-identical to the one before (SHA-256 7ca4f28f…).
`driver/host/src/firmware.c` defines them onto the software AICA and includes
`driver.c`. It also does what `crt0.s` does: clears the executor's state at
every boot, and on each Timer A interrupt advances the clock and rearms the
timer. Every register write still reaches the chip one at a time and in
order, so KYONEX, MCIPD and the timer act as they do on hardware.

The firmware image uploaded by `afx_init()` still decides the layout: the
executor reports the `asset_base` and `private_end` of its info block.

### A software AICA

`driver/host/emu` models:

- AICA RAM (2 MiB) and the register file at its chip offsets;
- Timers A to C, SCIEB/SCIPD/SCIRE with SCILV levels and the FIQ, and
  MCIEB/MCIPD/MCIRE for the SH4 interrupt;
- 64 voices: 16-bit PCM, 8-bit PCM, Yamaha ADPCM (PCMS 2 and 3) and noise,
  with forward loops, LPSLNK, linear interpolation and OCT/FNS pitch;
- the amplitude envelope (AR, D1R, DL, D2R, RR, KRS), TL, VOFF, DISDL/DIPAN
  and the DSP send (ISEL/IMXL);
- the pitch and amplitude LFOs;
- the resonant low-pass filter with its envelope (FLV0 to FLV4, FAR to FRR, Q,
  LPOFF). It uses the state-variable model that AICAforge already assumes when
  it encodes a cutoff, a coefficient of 2·sin(π·f/44100);
- the DSP, ported from MAME's `aicadsp.cpp` (BSD-3-Clause), with its ring in
  AICA RAM at RBP;
- the mixer: direct outputs, EFREG through EFSDL/EFPAN, and MVOL, at 44.1 kHz;
- the ARM7's interrupt line, as a hook the host's executor serves.

MAME's `aica.cpp` (BSD-3-Clause) is the reference for the voice engine, the
envelope rate tables and the LFO tables. MAME does not implement the filter.
Code taken from MAME keeps its notice. Flycast is GPL, so nothing is copied
from it.

### The SH4 library builds for the host with private shims

`driver/sh4/src` compiles unchanged against shim headers in
`driver/host/shim`. They supply `dc/spu.h`, `dc/g2bus.h`, `dc/asic.h`,
`kos/*.h` and `arch/cache.h` and rename every KOS function to an
`afx_host_` function. The library therefore defines no KOS symbol, and it
links next to enDjinn's KOS shim without a clash.

`driver/host/src/platform.c` implements the shims on the software AICA:

| Dreamcast | Host |
|---|---|
| `g2_read_32`/`g2_write_32` on `0xa0700000` and `0xa0800000` | register file and RAM under the bus lock |
| `spu_memload`, `spu_memset` | `memcpy`/`memset` into AICA RAM |
| `spu_dma_transfer` | `memcpy`, then the callback, before it returns; a test can hold one in flight, refusing others, until `afx_host_dma_finish()` |
| `spu_disable`/`spu_enable` | hold or release the ARM7 reset; disable also keys every channel off |
| `asic_evt_request_threaded_handler` | a worker thread, or a direct call without threads |
| `thd_pass`, `thd_sleep` | yield or sleep, and run the ARM7 for a while |
| `timer_ms_gettime64` | the monotonic clock |

### A host on the console's bus can lock it once per command

By default each `afx_host_g2_` access locks the bus by itself, and the
library's `g2_lock_scoped()` and `g2_fifo_wait()` do nothing. A host that runs
the library on a Dreamcast with an SDK of its own, rather than KOS, may set
`AFX_HOST_G2_LOCK=1`. The library then takes the bus once around each run of
accesses that must not be split, as it does under KOS's `g2_lock_scoped()`: a
command's sixteen words and its queue head, a read of the queue's tail, the
interrupt's clear with the event ring it announces, or an instance's observed
record. The host provides five more functions, which `shim/platform_shim.h` declares with
their contract:

- `afx_host_g2_lock()` returns with no interrupt handler running, no G2 DMA
  moving and the bus's FIFO empty. Its result, of type `AFX_HOST_G2_STATE`
  (`uint32_t` unless the host defines another), is everything
  `afx_host_g2_unlock()` needs to restore the interrupt mask and the DMA
  channels that were already suspended.
- `afx_host_g2_read_32_raw()` and `afx_host_g2_write_32_raw()` are one bus
  access each, with no lock of their own.
- `afx_host_g2_fifo_wait()` returns once the bus's FIFO and the AICA's are
  empty. The library calls it before every eighth word it writes, and
  sometimes without the lock.

Under the lock the library makes only raw accesses and FIFO waits, and never
locks again. An SDK whose own access call locks the bus for each word, as
Shinobi's `syG2Write` does, pays that lock seventeen times for a command
without this; with it, once. In Sonic Adventure 2's port on a console, that cut
a command from about 0.1 ms to about 0.03 ms.

`make -C driver/host check` runs the host tests twice, the second time with
`AFX_HOST_G2_LOCK=1`. There `src/platform.c` makes the lock the bus lock, and
aborts if the library locks twice, unlocks with another state, or makes any
but a raw access under it.

### A host on the console can let streams work their clock out

A stream needs the firmware's timer tick in most of its calls, and a tick read
over G2 costs more than the rest of the call. Under KOS a stream reads it once
in 64 ms and works it out from `timer_ms_gettime64()` in between. On the shim
headers it reads the tick in every call, unless the host sets
`AFX_HOST_STREAM_CLOCK_MS=64`. A host may set it if
`afx_host_timer_ms_gettime64()` counts the console's real time, each
millisecond in turn and none twice, and may be called from the interrupt that
ends a stream's transfer. A timer that steps by a frame, or follows anything
but the console's own clock, should leave it at 0: a PC does, since its AICA
runs with the renderer and not with the timer. The library checks the timer
against the clock's readings all the same, and reads the clock in every call
while they disagree (docs/design/stream-channel.md).

### Who advances the emulator

The AICA keeps time whether or not anyone listens:

- **Rendering.** `afx_host_audio_render()` produces samples and runs the
  timers, the voices and the DSP sample by sample. Each Timer A tick (1002 Hz)
  runs the executor's timer interrupt and four passes of its main loop. While
  a renderer runs (it rendered in the last 50 ms), only rendering advances
  time.
- **The wall clock.** Otherwise each SH4-side access first advances the chip
  by the time that has passed, at most 100 ms at once, and discards the sound.
  A program with no audio device, or one blocked in a loop that polls
  `afx_status_timer_ticks()`, still sees its flows advance.
- **Commands.** A write of the queue head runs one pass at once, so a command
  is taken as the console's main loop takes it, within microseconds. Library
  waits (`thd_pass`, `thd_sleep`) also run a pass, so a wait that cannot sleep
  (a browser) still sees the firmware answer.

Tests render explicitly and so control time exactly.

### Threads

One bus lock guards the chip. The renderer takes it for at most 32 samples at
a time (0.7 ms), so an SH4-side access waits no longer than that. Every
SH4-side access takes it.

The SH4 interrupt follows KOS's threaded handler: the library's mask hook
runs as the line rises, and a worker thread runs its handler outside the bus
lock and then unmasks. A build without threads (Emscripten by default) has no
worker. Its handler runs where a KOS worker could have run: at the end of a
render, at a library wait, and whenever a library call takes the library's
lock from outside, before it does. The handler therefore never runs inside a
library call. JavaScript runs one event at a time, so nothing else
interrupts library code there.

### The audio API

```c
#include <aicaflow/host_audio.h>
uint32_t afx_host_audio_rate(void);                       /* 44100 */
void afx_host_audio_render(int16_t *stereo, uint32_t frames);
```

Any thread may call `afx_host_audio_render`; while it runs, it is the clock.
enDjinn's
host audio gets a generic source hook, `enj_host_audio_source_set()`, which
mixes one more source into its SDL2 callback. A small glue object in AICAflow
attaches the renderer to it when `afx_init()` succeeds. The pc and web targets
share that code, since the web build uses Emscripten's SDL2.

## Builds

- `make -C driver/host` builds `libaicaflow_pc.a` and `afx_render`.
- `make -C driver/host web` builds `libaicaflow_web.a` with `emcc`.
- `driver/host/host.mk` is for enDjinn applications. Included before
  `base_link.mk`, it adds the library, the include paths and the glue for
  `ENJ_TARGET=pc-endjinn` or `web-endjinn`, and does nothing for the
  Dreamcast. The quickstart and dynamic SFX examples use it.
- `make check` (and `make -C driver/host check`) builds and runs the host
  tests; `make -C driver/host web-check` runs them under Node.

## Tests

- `test_aica`: voices programmed through the registers. Pitch over three
  octaves and a fractional FNS, 8-bit PCM, pan, a one-shot's end, release
  time against MAME's table, ADPCM sample by sample against AICAforge's
  decoder, and a DSP delay's echo to the sample.
- `test_host`: the firmware's executor and the SH4 library play the long
  fixture through the public API.
- The console checks, unchanged: `check_song`, `check_commands`,
  `check_banks`, `check_scenes` and `check_timer`. They cover songs (continue
  and new-play joins to the tick, restart while stopping, pause and resume),
  STOP behind ACTIVATE, replace, release when idle, held PATCH read back from
  the channel registers, banks, scenes with the DSP ring and streamed slots,
  and a 1002 Hz Timer A. On the host a DMA is an instant copy, so the scenes
  check's lock-time comparison passes trivially there.
- `afx_render` plays an AFM song as well as a flow: the continue-only song
  fixture renders bit-identical to the long flow, the same notes eight times.

None of these prove that the host sounds like the console. A clean
audio-only capture from the console is the reference for that, compared with
the same flow rendered on the host.

## As built

- **Executor.** The proposal ran the ARM7 image on an interpreter. Daniel
  asked for the cheaper route: `driver.c` compiled natively behind
  `aica_access.h`. A 20 s DKR song renders in 0.4 s instead of 1.7 s.
  The executor copies payloads through word pointers, as its ARM build
  allows, so the host library builds with `-fno-strict-aliasing`; without it,
  clang -O2 dropped PATCH values and the dynamic SFX engine stayed muted.
- **Clock.** The proposal let only rendering advance time. A loop that polls
  the timer, such as `check_commands`, then never ended without a renderer,
  so the chip now keeps wall-clock time when nothing renders.
- **Single-threaded delivery.** The interrupt also runs when a library call
  takes the library's lock. Without that, the dynamic SFX example waited
  forever in a browser for an instance to park.
- **enDjinn.** enDjinn opens its audio device when the source attaches.
  Programs that use AICAflow set `flags.no_snd_init`, so no device was open.
  It also gains `thd_pass`, `thd_sleep`, `timer_us_gettime64` and
  `timer_ms_gettime64` in its host KOS shim, which the examples use.
- **Tools.** `afx_render` plays a flow or song and its banks into a WAV,
  optionally with the room reverb, for listening without a console. A
  flow with several banks takes one file for each slot, in any order.
- **Tests.** The console checks (`driver/tests/check_*.c`) run unchanged on
  the host, with a test `kos.h` whose sleep renders. `make -C driver/host
  web-check` runs them under Node from an Emscripten build without threads.
  The checks use `#embed`; `tests/expand_embed.py` expands it for compilers
  without it, such as CI's clang 18.
- **Level.** The mix leaves the chip 1 dB below unity, before the int16
  clamp (`AICA_OUTPUT_TRIM`). At unity, as Flycast has it, SM64's sound test
  matched the console's RMS and crest factor within 0.3 dB but clipped 764
  samples in 14 sounds, where the console's capture had 4 single samples at
  full scale and no flat tops: the console's output path has more room above
  full scale than an int16 sum. DKR's music at its in-game gain (96/255)
  renders at about −17 dBFS RMS, between the console captures of its race
  (−12 dBFS) and title (−18 dBFS) music.

## Known limits

- The filter follows AICAforge's model, which has not been checked against
  hardware.
- MAME's envelope tables give the timing. The attack's shape is
  exponential, as on Yamaha's other chips; its exact curve is unverified.
- A KYONEX on a channel that is already keyed on does not retrigger it, as in
  MAME and Flycast.
- No AICA DMA, MIDI or EXTS inputs. The firmware uses none of them.
