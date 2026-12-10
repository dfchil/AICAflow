# AFX instruction language

[Documentation](../../../docs/README.md)

This is the bytecode inside a sample-free AFX image. It describes AFX file
version 7; that is distinct from the firmware SH-4/ARM7 ABI carried in the
status block.

The stream starts at **stream_offset** inside the AFX image. Its first
**setup_count × AFX_SETUP_BYTES** bytes are AICA register templates; optional
lane-map bytes, when AFX_FLAG_LANES is set, lie between those templates and the
stream. Every stream integer is little-endian. Instructions are byte-addressed
and need no individual alignment.

## Execution model

The ARM7 reads due instructions until it reaches a nonzero wait, completes or
parks the flow. A wait advances the flow's authored timeline; the scheduler
uses the shared AICA timer and keeps each instance's deadline independently.
The SH-4 assigns an instance's local channels to physical AICA channels before
activation. Thus the same flow can run concurrently without putting physical
channel numbers in the file.

With `AFX_VALIDATE_ASSETS=1` the host validates the complete stream before
upload, and an event burst must match the recorded work profile. Authoring
tools keep one flow's burst within `AFX_EXECUTION_BUDGET_*`; the runtime does
not refuse work. The executor runs every due event and reports its lateness.
Malformed, zero-length waits, unknown opcodes, bad channels, invalid masks and
a missing or early terminal instruction are rejected.

## Opcodes

| Byte | Instruction | Wire fields after opcode | Bytes | Meaning |
| ---: | --- | --- | ---: | --- |
| 00 | END | — | 1 | Complete the finite flow. Must be the final instruction. |
| 01 | WAIT8 | ticks:u8 | 2 | Wait 1–255 authored ticks. |
| 02 | WAIT16 | ticks:u16 | 3 | Wait 1–65,535 authored ticks. |
| 03 | WAIT32 | ticks:u32 | 5 | Wait 1–4,294,967,295 authored ticks. The executor splits very long waits safely. |
| 10 | NOTE | channel:u8 setup:u16 mask:u32 values[] | variable | Copy one setup template, override selected fields, then key on. |
| 11 | PATCH | channel:u8 mask:u32 values[] | variable | Update selected fields of a running or parked local channel. |
| 12 | KEYOFF | channel:u8 | 2 | Release the mapped AICA voice. It does not itself end the flow. |
| 13 | PARK | — | 1 | Stop execution without releasing the controlled flow. Must be final and requires AFX_FLAG_CONTROLLED. |
| 14 | NOTE_PL | channel:u8 setup:u16 pitch:u16 mix:u16 | 8 | Compact NOTE form: only PITCH and MIX/TOTAL_LEVEL override the setup. |
| 15 | PATCH_LEVEL | channel:u8 mix:u16 | 4 | Compact PATCH form: only MIX/TOTAL_LEVEL changes. |
| 17 | PATCH_ENV | channel:u8 env_ad:u16 | 4 | Compact PATCH form: only ENV_AD (attack and decay rates) changes. |
| 18 | PATCH_ENV_LEVEL | channel:u8 env_ad:u16 mix:u16 | 6 | Compact PATCH form: ENV_AD and MIX/TOTAL_LEVEL change. |
| 19 | NEXT | join:u8 | 2 | Songs only: the body of the section ends; the song moves to its next order position in this tick, the next section starting on the song's other executor (`AFX_JOIN_NEW`, 0) or on this one with its voices (`AFX_JOIN_CONTINUE`, 1). |
| 1a | FREE | channel:u8 | 2 | Songs only: the local channel's voice goes back to the song's pool. |

Opcode 0x16 was LOOP, gone with format API 6; a song's continue join
replaces it.

NOTE_PL, PATCH_LEVEL, PATCH_ENV and PATCH_ENV_LEVEL are compact encodings of
NOTE and PATCH; `afx_compact_opcode()` picks the one for a mask. PATCH_ENV
lets a flow shape a note's fade with the AICA envelope: a decay-rate change
mid-note takes effect at once, so a few rate changes can replace a run of
level steps.

The NOTEs between two WAITs start on the same sample. Each writes its voice's
registers and its key-on bit, and the executor writes the AICA's execute bit
once, before the next WAIT or at the end of its pass; the chip then starts
every voice whose key-on bit is set. A NOTE on a voice that is still keyed on
is the exception: that voice is keyed off, written and keyed on at once.

A finite one-shot normally emits NOTE, one or more WAITs, KEYOFF, any intended
release-tail WAIT, then END. A looping source sample does not make a flow
infinite: it still needs an authored KEYOFF and END. PARK is reserved for
SH-4-controlled flows.

A song (AFM, [song sections](../../../docs/design/song-sections.md)) is
sections played in an order. Each section's stream has one NEXT at its body
length; after a new-play NEXT come the section's tail events (its voices'
key-offs and releases), then END; after a continue NEXT only END. The stream
is delta-timed, so a join is a cursor move: the next section starts in the
tick NEXT runs, gapless and drift-free. A continue join keeps the executor and
its voices, so a voice sounding at the join keeps sounding, as across a loop.
At the end of the order the song goes on at its loop index, reported to the
host as a loop (the loop count in the observed state word;
`afx_set_loop_callback`); a song without one ends when its last executor does.

## NOTE and PATCH field masks

A mask bit selects one 16-bit value. Values occur in ascending field-number
order. Therefore an instruction is base bytes plus 2 × popcount(mask) bytes.

| Bit | Field | AICA register word represented |
| ---: | --- | --- |
| 0 | CONTROL | playback format, high sample address and loop/key bits |
| 1 | SAMPLE_LOW | low sample-address word |
| 2–3 | LOOP_START, LOOP_END | loop points |
| 4–5 | ENV_AD, ENV_DR | amplitude envelope attack/decay/release words |
| 6 | PITCH | pitch register |
| 7 | LFO | LFO register |
| 8 | DSP_SEND | DSP routing/send word |
| 9 | DIRECT | direct path, pan and filter-Q word |
| 10 | MIX | total-level and LPF mixer word |
| 11–15 | FILTER_LEVEL0 … FILTER_LEVEL4 | filter envelope levels |
| 16–17 | FILTER_AD, FILTER_DR | filter envelope rates |

NOTE accepts the low 18 bits represented above. PATCH accepts the same mask
except CONTROL and SAMPLE_LOW, which return AFX_BAD_COMMAND. A NOTE setup
index must be below setup_count; channels used by NOTE, PATCH and KEYOFF must
be below required_channels.

A NOTE copies its setup template and applies its masked values. A PATCH
updates the channel's running register state. Sample binding, format, loop mode
and source are set by NOTE; use KEYOFF to release a voice.

## Termination and timing constraints

- The stream contains exactly one terminal END or PARK, and it is last.
- WAIT values are nonzero.
- Only a controlled flow may end with PARK.
- A flow contains no NEXT or FREE. In a song, a section's stream has exactly
  one NEXT, at its body length, and ends with END; only END follows a
  continue NEXT; there is no PARK. At a new-play join the song's other
  executor must have ended in an earlier tick, and the validator plays the
  order through one wrap of its loop to check that, the voices held at once
  and the work of both executors in a tick (`afx_song_validate`).
- A normal flow must use END; keying off a voice does not automatically retire
  the instance.
- The AFX header tick-rate numerator and denominator define authored ticks.
  Instance tempo scaling changes playback speed without changing the file.
- The compiler/host calculate burst work between waits and reject a declared
  work profile that disagrees with the stream.

Use `afx_encode_event()` and `afx_decode_event()` from
[`codec.h`](../include/aicaflow/codec.h) to encode and decode events.
