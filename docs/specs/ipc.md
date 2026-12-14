# SH-4 ↔ ARM7 IPC

[Documentation](../README.md)

The fixed IPC area is the control plane between the SH-4 host library and the
ARM7 executor. Applications should use the public SH-4 API in
driver/sh4/include/aicaflow/host.h, not write the queue directly. This document
describes the wire contract used by that API.

The current firmware ABI is 17 and its fixed layout ID is defined in
driver/include/aicaflow/protocol.h. Bootstrap rejects a firmware image that
does not report matching values.

## Shared memory

| Region | Address | Owner | Purpose |
| --- | ---: | --- | --- |
| Status | 0x1fcec0 | ARM7 writes | ABI/layout, capabilities, timer, asset range, DSP result and stack margin; 96 bytes |
| Command queue | 0x1ff7c0 | SH-4 publishes; ARM7 consumes | 64 fixed-size commands; its header also holds the ARM7's event ring (Status reports below) |
| Observed slots | 0x1fcf20 | ARM7 writes | durable state/result for up to 64 flow slots |
| Channel maps | 0x1fd720 | SH-4 prepares | five 64-byte local-to-physical channel-map arenas |

Each map entry is one byte: channel 0–63, or `0xff` for unused entries.
Map allocations start on four-byte boundaries and round up to whole words so
SH-4 uploads and clearing cannot overwrite neighbouring maps. The actual channel
count excludes padding. Allocations prefer the channel-count arena and spill
into other arenas when needed. A released map's entries stay, and the SH-4
keeps a copy of what the arenas hold: a new map is written only when its
place doesn't hold the same entries already, under the G2 lock of the
ACTIVATE that names it, and among the free places for a map of up to four
channels one that holds them is taken first.

The full placement, including private ARM7 state and stacks, is in
[Memory layout](../memory.md). All fields are little-endian. The queue is
single producer/single consumer: SH-4 advances head after publishing a command;
ARM7 advances tail after consuming it.
The ring holds 64 commands. A full ring returns `-AFX_IPC_FULL` without
overwriting queued commands; callers may retry after ARM7 makes room. ARM7
consumes at most eight commands per main-loop pass. Authored AFX events do not
use this queue. ABI 8 requires rebuilding the host library and firmware together.

## Command record

Every record has 32 bytes of the ring, eight words, which is what the G2
FIFO holds:

| Offset | Size | Field |
| ---: | ---: | --- |
| 0 | 4 | command word: opcode, flags and reference |
| 4 | 4 | caller sequence, or the command's value |
| 8 | 24 | opcode-specific payload |

A command is its first words. The SH-4 writes as many as the command has and
the ARM7 reads no more, so the words after them are what an earlier command
left in that record. The SH-4's time for a command is the FIFO's draining,
about half a microsecond a word:

| Command | Words |
| --- | --- |
| STOP, PAUSE, RECYCLE | 2: command word, sequence |
| INSTANCE_GAIN, INSTANCE_TEMPO | 2: command word, value |
| PATCH of one field (`AFX_PATCH_SINGLE`) | 2: command word, value |
| PATCH of more | 3 and one for each two values |
| DSP_ENABLE, DSP_DISABLE | 4 |
| LANE_SET | 4 and the values' words up to the mask's last lane |
| REBUILD | 7 |
| ACTIVATE | 8 |

The command word (`AFX_CMD_WORD` in protocol.h) holds:

| Bits | Field |
| ---: | --- |
| 0–3 | opcode |
| 4–7 | command flags |
| 8–15 | the reference's slot index + 1; 0 for none, `0xff` for the DSP scene (`AFX_DSP_SCENE_REFERENCE`) |
| 16–31 | the reference's generation |

Queueing means only that the SH-4 published the request. The ARM7 reports the
outcome back (see Status reports below), and afx_instance_status() shows it. Handle
generation prevents stale instance references from targeting a recycled slot.

## Commands

| Opcode | Public API | Meaning |
| --- | --- | --- |
| ACTIVATE | afx_instance_activate | Start a validated AFX image with a channel map and bank base/size. |
| STOP | afx_instance_stop | Stop and release its mapped voices. |
| PAUSE | afx_instance_pause | Freeze its timeline without discarding flow state. |
| REBUILD | afx_instance_rebuild, afx_instance_seek | Restore SH-4-reconstructed channel state and resume or seek. |
| RECYCLE | (AICAflow's event thread) | Retire a completed or stopped slot for reuse; sent when an instance ends. |
| PATCH | afx_instance_patch | Write selected complete AICA register words for one local channel. |
| INSTANCE_GAIN | afx_instance_gain | Apply linear instance gain, 0–255. |
| INSTANCE_TEMPO | afx_instance_tempo | Set one whole-flow Q8.8 tempo scale. |
| LANE_SET | afx_instance_lanes_set | Update persistent lane gain/mute/pan/DSP-send/pitch modifiers. |
| DSP_ENABLE | afx_dsp_scene_program or afx_dsp_scene_program_ring | Install the one scene DSP program and optional delay ring. |
| DSP_DISABLE | afx_dsp_scene_disable | Disable the scene and return its reserved ring. |

NOP is reserved. The command payload layouts are the fixed C types
afx_patch_payload_t, afx_rebuild_payload_t, afx_lane_payload_t and
afx_dsp_payload_t in protocol.h. ACTIVATE's afx_activation_t doesn't fit as
it is: `afx_activation_pack()` packs its fields into the payload's first 190
bits, and `afx_activation_unpack()` reads them back (Activation below).

INSTANCE_GAIN and INSTANCE_TEMPO report nothing, so they have no sequence:
their second word is the gain, or the period in ticks per authored tick.

A PATCH has two forms. Of one field, with `AFX_PATCH_SINGLE` in the
command's flags, it has no sequence either: its second word is the channel,
the field and the value (`AFX_PATCH_SINGLE_WORD`). What the ARM7 refuses of
it, it reports under the sequence the instance's record has. Of more
fields, the payload is a target word, the channel and the mask of the fields
(`AFX_PATCH_TARGET`), and up to ten values; the host splits a larger call
into two commands. A LANE_SET carries up to 16 lanes, and the host splits a
larger call the same way.

DSP commands use flags=1. ENABLE supplies the allocated ring address and byte
size (both zero for no ring). ARM7 validates the 2 KiB alignment, supported
size and arena bounds. DISABLE requires both zero and is safe to retry. SH4 owns the allocation until disable is
acknowledged; timeout alone never permits freeing it.

## Results and observations

The ARM7 publishes one afx_observed_t per flow slot. Its epoch is odd while
being updated and even when stable; SH-4 reads a matching stable epoch. It
contains the reference, state, command sequence, result, stream position, next
deadline and maximum lateness detail. The state word holds the AFX_* state in
its low byte (`AFX_STATE_MASK`); for a live instance (RUNNING, PAUSED, PARKED)
the number of loops a song has taken, modulo 256, sits above it
(`AFX_STATE_LOOPS_SHIFT`), so a loop changes the word and is news. DONE, ERROR
and FREE records carry the plain state. A flow's position is image-relative; a
song's is `AFX_SONG_POSITION(order position, stream offset)` of its newest
section, and the record a loop publishes has the join's tick as next_deadline.
REBUILD takes a song's position in the same form. ACTIVATE of a song with a
pool (`AFX_FLAG_POOL`) names its voices through the channel map and its
runtime block through `runtime_units` (address / 32).

### Status reports

The IPC carries commands from the SH-4 to the ARM7 in the queue, and reports
from the ARM7 back. A record whose reference, state, sequence or result
changed is news. After writing it, the ARM7 appends the slot index to the event
ring in the queue header (event_head, event_overflows and 16 one-byte entries
in its 32-byte region; event_tail in the SH-4's) and sets the software
interrupt bit (bit 5) of MCIPD (`AFX_AICA_MCIPD`), which raises the AICA's
main-CPU interrupt, KOS event `ASIC_EVT_SPU_IRQ`. With the ring full it counts
an overflow instead. A RUNNING record republished with only a new position,
deadline or detail is not news. The firmware also raises the interrupt once
after boot.

The queue header's ARM7 region also holds `boots`, the firmware's starts
since `afx_init()` cleared the region: 1 while all is well. A firmware that
starts again under the program (a reset that no `afx_init()` asked for) has
lost every instance and begins its queue counters at zero, so the SH-4's
commands would never run again. At such a start it keeps the count, adds one,
and counts an overflow as well. The firmware leaves MCIEB alone, so the boot
interrupt of such a start reaches the SH-4 through the bit `afx_init()` set. The worker looks at `boots` only when it finds
an overflow, so a report costs no read more than before; a count other than 1
ends the library's use of the firmware: it reads no record, sends no command
(`-AFX_UNSUPPORTED`), and `afx_restarted()` returns true until the program
calls `afx_shutdown()` and `afx_init()`.

At `afx_init()` the SH-4 registers a KOS threaded handler, enables bit 5 in
MCIEB, and fails with `AFX_TIMEOUT` if the boot interrupt does not arrive. In
interrupt context the handler only masks the ASIC event; KOS calls that part
again for every other ASIC interrupt while the line is raised, and its worker
wakeups coalesce. The worker thread clears the bit through MCIRE, reads MCIPD
back so the clear has landed, takes the slot indices from the ring (every live
slot after an overflow), reads those records and unmasks. A record published
before the clear is visible to those reads; one published after it raises the
interrupt again, which arrives on unmask.

Every read is a G2 access, so the worker reads no more than a report needs. Of
the ring it reads the words that hold the new events, one for most interrupts.
Of a record that says the instance runs or is parked as before, or that the
slot is free, it reads the epoch, reference, state, sequence and result, and
the epoch again: six reads. A record with a new loop count, a pause, an end
or a result other than OK it reads whole, nine reads, since those report a
position, a deadline or a detail.

When a record shows an instance DONE or ERROR, the worker frees its channels,
as the ARM7 keeps no context for it, and queues RECYCLE; when the FREE
acknowledgement arrives, it frees the instance's map and slot and calls the end
callback, without the host lock held. While the worker holds the lock, other
host calls wait for it, as they wait for another call; only an upload holding
it makes them return AFX_BUSY.

STOP and PAUSE are queued behind whatever the instance already has in the
queue, as the ARM7 takes commands in order; the host awaits only the latest
command's sequence. A queued STOP frees the instance's channels at once: an
ACTIVATE that takes them is queued after it. Its map stays reserved until
RECYCLE, since the ARM7 reads it until the STOP. When the queue is full, the
host holds a STOP or PAUSE back and queues it before the next command, or when
the worker next runs.

`afx_instance_status()` has state, sequence and result as last reported, but
position, deadline and detail only as of the instance's last loop, pause, end
or refused command, and zero before any.
`afx_instance_refresh()` reads one record whole now. The program must not hook
`ASIC_EVT_SPU_IRQ` or MCIEB bit 5 itself.

The states are FREE, RUNNING, PAUSED, PARKED, DONE and ERROR. An IPC command
can be accepted into the queue yet later produce an error, for example because
the instance became stale or a rebuild payload fails validation. DSP completion
is reported separately by dsp_sequence and dsp_result in the status block.

ABI 9 adds the loop count to the state word; a host that masks the state as
ABI 9 does reads ABI 8 records unchanged, but an ABI 8 host misreads a looped
instance's state, so firmware and host move together.

ABI 10 changes no record: its firmware decodes the compact PATCH_ENV and
PATCH_ENV_LEVEL forms, which ABI 9 firmware rejects, so a host whose
validator accepts them requires it.

ABI 12 changes no record either. A PATCH command on a channel that has not
sounded since activation (or since a PAUSE or REBUILD) holds for that
channel's first NOTE: the NOTE keeps the patched words instead of its
template's, as if the PATCH had come just after it. The firmware records only
which fields are held; the registers keep their values, and the voice's bases
the projected ones (TOTAL_LEVEL, DIRECT, PITCH, DSP_SEND). A flow's own PATCH
instructions hold nothing. ABI 11 firmware lets the NOTE overwrite the PATCH.

ABI 13 changes no record. ACTIVATE accepts `AFX_FLAG_BANKS`, which ABI 12
firmware refuses as a bad command. With it, the payload's bank is slot 0, and
the bank table at the end of the image gives slots 1–3. Activation checks that
the table lies in the image and that every slot it fills lies in the asset
arena. A NOTE or REBUILD state whose address bits 21–22 name slot 1–3 reads
that slot's entry and fails with `AFX_BAD_SAMPLE` when the slot is empty or the
offset lies past its bank. Without the flag, those bits stay part of a slot 0
offset, as before.

ABI 15 halves the command record to 32 bytes and doubles the ring to 64
records, so the queue keeps its 2,112 bytes and its address. The status block
grows from 80 to 96 bytes, which puts the observed slots, the channel maps
and the ARM7's private state on 32-byte boundaries. The opcode, flags and
reference share one word; PATCH carries eight values instead of 22 and
LANE_SET 16 lanes instead of 32. ACTIVATE is bit-packed, and its start tick is
the low 16 bits of the deadline: the SH-4 reads the clock under the command's
own G2 lock, and the ARM7 takes the deadline nearest its own clock with those
bits. An ABI 14 host and ABI 15 firmware, or the reverse, refuse each other at
bootstrap.

ABI 16 makes a command as long as what it has to say (Command record above):
the SH-4 no longer writes the unused words as zeros, and the ARM7 no longer
requires them zero. INSTANCE_GAIN, INSTANCE_TEMPO and a PATCH of one field
carry their value in place of a sequence. A PATCH of more fields has its
channel and mask in one word and carries ten values instead of eight. ABI 15
and ABI 16 refuse each other at bootstrap.

ABI 17 counts the firmware's starts in the queue header (Status reports
above), in the word that padded its ARM7 region. An ABI 16 firmware leaves
the word zero, which an ABI 17 host would read as a restart at the first
overflow; the two refuse each other at bootstrap.

## Activation

ACTIVATE's payload holds these fields, from bit 0 of the payload's first
little-endian word up (`AFX_ACTIVATION_FIELDS`); the 2 bits after them are zero:

| Field | Bits | Meaning |
| --- | ---: | --- |
| image_units | 16 | image address / 32 |
| start_tick_low | 16 | the deadline's low 16 bits |
| bank_base_units | 16 | bank address / 32; zero without a bank |
| runtime_units | 16 | a pool song's runtime block address / 32; else zero |
| image_size | 21 | image bytes |
| stream_offset | 21 | instruction stream offset in the image |
| stream_size | 21 | instruction stream bytes |
| bank_bytes | 21 | bank bytes; zero without a bank |
| setup_count | 17 | setup templates, at most 65,536 |
| map_offset | 9 | channel map address − the first map arena |
| required_channels | 7 | local channels, 1–64 |
| flags | 9 | `AFX_FLAG_*` |

The setups start at the image's start, or after a song's image header
with `AFX_FLAG_SONG`, so the payload doesn't carry their offset. The bank base
is a 16-bit address in 32-byte units. REBUILD sample address words are bank-relative,
not absolute AICA addresses. PATCH rejects CONTROL and SAMPLE_LOW. Firmware and host must be upgraded
together. File layouts are unchanged, but AFX streams that PATCH CONTROL or
SAMPLE_LOW are now rejected.
It never carries AFB/AFX file parsing, MIDI events, sample-name lookup, a seek
index or an authoring profile.
