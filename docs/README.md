# AICAflow documentation

[Project overview](../README.md)

## Guides

- [Getting started](getting-started.md) — prerequisites, builds and playback.
- [Integration](integration.md) — load assets and control playback.
- [Lifetime](lifetime.md) — instances, banks and resource ownership.
- [Dependencies](dependencies.md) — setup and version updates.
- [Testing](testing.md) — host checks and hardware verification.
- [Host backend](design/host-backend.md) — AICAflow on a PC or in a browser,
  with a software AICA.
- [Streams](integration.md#streams) — sample data the program produces while
  it plays; [design and console checks](design/stream-channel.md).
- [ADX decoding](adx.md) — CRI ADX files to a stream's PCM, with the SH-4's
  decoding in assembly.
- [A C library without files](integration.md#a-c-library-without-files) —
  `AFX_NO_FILE_IO`, for the Katana SDK and other C libraries without `fopen()`.
- [Splash screen](../driver/splash/README.md) — the AICAflow splash in any KOS
  program.
- [Song sample streaming](design/song-sample-streaming.md) — an idea for later:
  stream a song's samples by an offline plan instead of keeping them all resident.
- [Release verification](release-check.md) — candidate checks and remaining work.

## Reference

- [DSP](dsp.md) — programming guide and instruction cheatsheet.
- [Memory layout](memory.md) — AICA RAM and reservations.
- [Runtime ABI](specs/runtime.md) — firmware bootstrap and execution.
- [SH4/ARM7 IPC](specs/ipc.md) — commands, observations and status reports by interrupt.
- [Runtime asset formats](../driver/format/docs/assets.md) — AFB, AFX, AFC and AFI.
- [AFX instruction language](../driver/format/docs/instruction-language.md) — control-stream bytecode.
- [Public format code](../driver/format/README.md) — portable headers and codec.
- C API: [playback](../driver/sh4/include/aicaflow/host.h),
  [banks](../driver/sh4/include/aicaflow/bank.h), [DSP](../driver/sh4/include/aicaflow/dsp.h),
  [streams](../driver/sh4/include/aicaflow/stream.h), [ADX](../driver/sh4/include/aicaflow/adx.h),
  [splash](../driver/splash/include/aicaflow/splash.h),
  [pan positions](../driver/include/aicaflow/pan.h).
- [Driver contract](../driver/CONTRACT.md) and [ARM7 executor](../driver/arm7/README.md).

## Examples and tools

- [Quickstart](../examples/quickstart/README.md) — minimal playback.
- [Multiple DSP effects](../examples/multiple_dsp_effects/README.md) — independent effect paths.
- [DSP effects player](../examples/dsp_effects_player/README.md) — preset audition.
- [Dynamic SFX](../examples/dynamic_sfx/README.md) — live sound controls.
- [Music player](../examples/music_player/README.md) — playlist, profiles and visualisation.
- [Sunrise](../examples/sunrise_player/README.md) — a song that swaps sample banks while it plays.
- [Player framework](../examples/player_framework/README.md) — shared example UI.
- [Runtime tools](../tools/README.md) — tuner, sound test and asset validator.
- [Sound test](soundtest.md) — the same script on the host and the console,
  compared sound by sound.
- [Tuner reference](tuner.md) and [server setup](../tools/tuner/server/README.md).

## Asset authoring

[AICAforge documentation](https://github.com/dfchil/AICAforge/blob/main/docs/README.md)
covers importers, bank building, profiles, authoring formats and asset tests.
See [asset licences](../ASSET_LICENSES.md) for distributed example inputs.
