# Runtime ABI

[Documentation](../README.md)

## Responsibilities

The SH-4 owns the AICA RAM arena, firmware bootstrap, AFB validation and
upload, AFX validation and bank binding, asset lifetime, instance handles,
seeking, live register updates and DSP scene installation. The ARM7 owns the
bounded scheduler and writes AICA channel/DSP registers. It never parses a
file, allocates sample memory or looks up a sample by name or index.

The firmware reports its ABI, layout ID, asset base and fixed asset limit in
the fixed status block. The host rejects a firmware image whose ABI or layout
does not match its headers. See [the memory map](../memory.md).

## Control flow

An AFX image has a fixed 80-byte header followed by relocation records and an
aligned image. The image begins with `setup_count` AICA register templates
(`AFX_SETUP_BYTES` each), then a timed bytecode stream. Its header binds it to
one 64-bit AFB identity; identity zero is allowed only for a flow with no
sample relocation.

The relevant stream operations are `WAIT8`, `WAIT16`, `WAIT32`, `NOTE`,
`NOTE_PL`, `PATCH`, `PATCH_LEVEL`, `PATCH_ENV`, `PATCH_ENV_LEVEL`, `KEYOFF`,
`PARK` and `END`, and in songs `NEXT` and `FREE`. A finite
sound must explicitly reach `KEYOFF` then `END`, even if its source sample
loops. `PARK` is only for a controlled flow that the SH-4 will resume or stop.
A song (AFX_FLAG_SONG) plays sections in an order joined by `NEXT`, in the
same tick, gaplessly; a continue join keeps the executor and its voices, a
new-play join starts the next section on the song's second executor, from a
voice pool, while the last one plays its tail. Each wrap of the order to the
loop index is reported as a loop; the SH-4 stops a looping song.

[AFX instruction language](../../driver/format/docs/instruction-language.md) specifies every opcode,
field mask, byte layout and stream validation rule. [SH-4 ↔ ARM7 IPC](ipc.md)
specifies the separate control queue; it is not part of an AFX file.

At upload, the SH-4 validates the AFX and every relocation against the bound
AFB payload and uploads the image unchanged. Activation supplies the bank base
in 32-byte units and the bank size. ARM7 adds that base when applying sample
addresses and rejects starts outside the bank. Noise bypasses address resolution.
A flow with `AFX_FLAG_BANKS` plays from up to four banks: the SH-4 checks each
relocation against the bank of its slot and fills the bank table at the end of
the image, and the ARM7 takes slots 1–3 from that table.
NOTE and reconstructed seek state use bank-relative addresses; there is no
sample-table lookup on ARM7. PATCH rejects CONTROL and SAMPLE_LOW; sample
binding, format, loop mode and source are set by NOTE, and KEYOFF stops a voice.

## Live control and DSP

The command queue carries activation, stop/pause/rebuild/recycle, register
patches, per-instance gain and tempo, lane values, and DSP enable/disable.
Register fields cover the ordinary AICA channel controls: sample format and
address, loop points, envelope, pitch, LFO, direct path, filter, mixer level
and DSP send.

SH4 maintains seek reconstruction and lane state. It writes the scene
program's registers itself, at install and for a coefficient changed in
place, with no command to ARM7. A DSP scene may
own an external delay-ring allocation without changing the asset ceiling, as
described in [Memory layout](../memory.md).

## Lifetime rule

Load an AFB, then upload each AFX bound to it. A flow retains its banks, so a
bank release fails while a dependent flow exists. Stop/free flows before
releasing their bank. More operational detail is in
[lifetime](../lifetime.md) and the public C API comments in
[`host.h`](../../driver/sh4/include/aicaflow/host.h).
