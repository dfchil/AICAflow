# AICAflow

<p><img height="96" src="./docs/img/aicaflow.svg" alt="AICAflow logo" /></p>

AICAflow is a Dreamcast audio runtime for the Yamaha AICA.
[AICAforge](https://github.com/dfchil/AICAforge) is its standalone native
authoring toolchain: MIDI/SoundFonts, raw PCM, N64 CSeq/ALBank and Sega MultiPCM
VGM/VGZ become sample banks and timed AICA register flows.
SH4 owns AICA RAM, asset validation, bank binding, instances, seeking, live
controls and DSP scenes. ARM7 schedules prepared commands and writes AICA
registers.

## Features

- **Music and sound effects from sample banks.** A flow is timed AICA
  register commands that the ARM7 plays on the AICA's own timer, so it
  doesn't drift. One flow can take its samples from up to four banks, so a
  level's music can share a resident core bank instead of copying it.
- **Songs** play sections in an order and loop back to a loop point with no
  gap. One section can ring out while the next starts, and instances of one
  song can overlap. ([Songs](docs/integration.md#songs))
- **Scenes** load a scene's banks, flows and DSP delay ring into one planned
  block of AICA RAM and free it again without fragmenting memory. A slot in a
  scene can be refilled in place, a chunk at a time, while other sounds play.
  ([Scenes](docs/integration.md#scenes))
- **Live control** of each playing instance: gain, tempo from 1/16× to 16×,
  pause, seeking through optional checkpoints, and register patches on
  running voices. Lane controls set gain, mute, pan, DSP send and pitch for a
  group of voices.
  ([Live controls](docs/integration.md#shared-banks-and-live-controls))
- **DSP effects:** programs built in C from helpers for delay, ping-pong,
  room reverb, filters, ring modulation and modulated delay. A coefficient,
  such as a reverb level, can change while the program runs.
  ([DSP](docs/dsp.md))
- **Streams** play sound that the program produces while it plays, such as
  decoded music, speech or a movie's sound track: PCM16 or AICA ADPCM, up to
  four channels and 88.2 kHz, moved to AICA RAM by G2 DMA.
  ([Streams](docs/integration.md#streams))
- **ADX decoding:** CRI ADX music and speech decoded for a stream, in SH-4
  assembly that takes about 0.3% of the CPU for 44.1 kHz stereo.
  ([ADX](docs/adx.md))
- **Equal-power panning** turns a game's pan position into the AICA's pan
  steps as other engines and mixers do.
  ([Pan positions](docs/integration.md#pan-positions))
- **Validated assets:** banks and flows are checked before they can play, and
  the firmware image is versioned with the host library.
  ([AFX validation](docs/integration.md#afx-validation))
- **Off the console too:** a software AICA runs the same library and firmware
  code on a PC or in a browser, and `afx_render` plays a flow into a WAV.
  ([Host backend](docs/design/host-backend.md))
- **A splash screen** with the AICAflow logo and a fanfare, in one call.
  ([Splash screen](#splash-screen))
- **Fits other runtimes:** a build without file loads for C libraries without
  `fopen()`, such as Sega's Katana SDK, and a build without KOS's own sound
  driver. ([Integration](docs/integration.md))
- **Tools:** [AICAforge](https://github.com/dfchil/AICAforge) for authoring,
  a [tuner](docs/tuner.md) that stays on the console and takes assets and DSP
  programs over the network to audition, and a [sound test](docs/soundtest.md)
  that plays the same script on the PC and the console for comparison.

## Playback model

- One sampled-flow model: one AFB plus one AFX. AFX never embeds samples.
- One versioned firmware image: `firmware/aicaflow.drv`.
- AFB/AFX validation rejects incompatible banks and malformed relocations
  before an instance can play.

## Build an example

```sh
git clone https://github.com/dfchil/aicaflow.git
cd aicaflow
make dependencies
source /opt/toolchains/dc/kos/environ.sh
make examples
```

The checked-in firmware means this needs no ARM7 compiler. Run `make check` for
host validation; maintainers with the ARM toolchain run `make firmware-check`
to reproduce the release image.

Examples use the pinned AICAforge submodule
at `dependencies/AICAforge/`. `make dependencies` initializes the required
checkouts explicitly and non-recursively; `make examples` builds the toolchain.
Alternatively pass `AICAFORGE_BIN=/absolute/AICAforge/build`.
See [Dependencies](docs/dependencies.md) and [Testing](docs/testing.md).
`make check` requires neither AICAforge nor a Dreamcast toolchain.

## Files and ownership

| File | Purpose | Used where |
| --- | --- | --- |
| `.afb` | Encoded sample bank | Payload in AICA RAM |
| `.afx` | Timed register commands and reusable note setups | Image in AICA RAM |
| `.afc` | Optional seek checkpoints | SH4 RAM only |
| `.afi` | Optional binary sample catalog | SH4 code only |

Several flows can share one resident bank. A flow binds to one bank, or to up
to four with `AFX_FLAG_BANKS`; it does not contain samples or look them up by
instrument name at runtime.
AFC checkpoints stay in SH4 RAM. See the
[format reference](driver/format/docs/assets.md) for layouts, bindings and limits.

## Included examples

- [Quickstart](examples/quickstart/README.md) — minimal generated AFB/AFX playback.
- [Multiple DSP effects](examples/multiple_dsp_effects/README.md) — separate and simultaneous dual-effect audition.
- [DSP effects player](examples/dsp_effects_player/README.md) — interactive DSP-preset audition player.
- [Dynamic SFX](examples/dynamic_sfx/README.md) — SH4-controlled pitch, position and intensity changes.
- [Music player](examples/music_player/README.md) — three classical MIDI/SoundFont demonstrations.
- [Logo splash](examples/logo_splash/README.md) — the AICAflow splash screen on its own, in a plain KOS program.

The persistent BBA tuner is a development tool at `tools/tuner/server`; build
it with `make tools`.

Interactive examples use the pinned `dependencies/enDjinn` submodule. The core
driver and the logo splash do not. `music_player` downloads its declared MIDI and SoundFont
inputs on its first build; see its README to supply a different SoundFont.

## Splash screen

[`driver/splash`](driver/splash/README.md) builds `libaicaflow_splash.a`: the
AICAflow chip turning in out of the fog and coming close, then the camera
pulling back to the logo as "flow" fades in, to a short fanfare that spells the name,
A–C–A, and lands on a chord the DSP rings. Any KOS program that uses AICAflow can play it with one call,
`afx_splash_run()`, or drive it from its own frame loop. It needs only KOS and
AICAflow.

## Documentation

See the [documentation index](docs/README.md) for guides and specifications.
Asset licences are in [ASSET_LICENSES.md](ASSET_LICENSES.md).

Game ROMs, extracted Nintendo/Sega samples and soundtracks are not distributed here.
