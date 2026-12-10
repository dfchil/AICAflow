# AICAflow

<p><img height="96" src="./docs/img/aicaflow.svg" alt="AICAflow logo" /></p>

AICAflow is a Dreamcast audio runtime for the Yamaha AICA.
[AICAforge](https://github.com/dfchil/AICAforge) is its standalone native
authoring toolchain: MIDI/SoundFonts, raw PCM, N64 CSeq/ALBank and Sega MultiPCM
VGM/VGZ become sample banks and timed AICA register flows.
SH4 owns AICA RAM, asset validation, bank binding, instances, seeking, live
controls and DSP scenes. ARM7 schedules prepared commands and writes AICA
registers.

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

Several flows can share one resident bank. A flow always binds to exactly one
bank; it does not contain samples or look them up by instrument name at runtime.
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
