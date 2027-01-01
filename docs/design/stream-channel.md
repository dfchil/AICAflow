# Stream channels

`<aicaflow/stream.h>` plays sample data that the program produces while it
plays: decoded music, speech, a movie's sound track.

## How it works

A stream uses only what flows already have, so the ARM7 firmware and the
host/firmware ABI are unchanged.

- One bank holds a ring per channel, silent at first.
- A flow built by the library keys on one looping voice per channel in one
  tick and then parks.
- `afx_stream_write()` copies planar data into SH-4 staging buffers. Whole
  32-byte blocks move to the rings by G2 DMA, chaining one transfer per
  channel (two across the wrap) from the completion interrupt.
- `afx_stream_write_lent()` skips the copy where it can: when nothing is
  staged and each channel's data is 32-byte aligned, the transfers read the
  whole blocks from the caller's buffers, and only a part block is staged.
  The batch counts as written but not yet committed until its last transfer
  ends; `afx_stream_lending()` says when that is. A lent batch that finds
  the channel busy, with another stream's batch or an upload, waits as it
  is and starts when that transfer ends; stalled batches go before staged
  ones there.
- The play position is computed from the firmware's timer tick since the
  instance's start tick, 44 output samples to a tick, scaled by the pitch
  word. Both run off the AICA's sample clock. Writing stays four ticks behind
  the computed position: a voice is keyed on a little after its start tick,
  and on a console one tick let new data overtake it by up to 45 samples. Each call looks at the tick
  once at most, and a transfer's completion once for all streams: a call
  is short against a tick, and an older tick only makes the room to write
  smaller.
- A look at the tick is a G2 read once in 64 ms for each stream. In between
  the stream works the tick out from the host's millisecond timer: when the
  timer is e ms past the reading, more than e - 1 ms and less than e + 1 ms
  have passed, and a tick is 0.9977 ms, so the clock has gained e - 1 ticks
  at least and e + 2 at most. The stream takes e - 2, which keeps
  `afx_stream_played()` and the room to write on the safe side for a timer
  up to 1.3 % off as well, and allows for the four more where it asks what
  may have played. A reading during which the millisecond changed is not
  kept.
- The timer is checked, not trusted. Each reading is compared with the
  timer's count since the stream's anchor, an earlier reading at least a
  quarter of a second before it: the ticks gained must be the milliseconds
  and 0.23 % more, to within 3 ticks and 0.8 %. The streams work the tick out
  only once a reading has agreed. One that disagrees becomes the anchor, and
  every stream reads the tick in each call until one agrees again, so an
  overclocked console, whose timer runs fast, plays as it did. A host whose
  timer does not follow the console's time by design, as a PC's, reads the
  tick in every call (`AFX_HOST_STREAM_CLOCK_MS`,
  docs/design/host-backend.md).
- An underrun is counted, and writing resumes a few milliseconds ahead of the
  play position. Until then the ring repeats old data.

The module is linked only into programs that call `afx_stream_open()`; the
upload code reaches it through three function pointers.

## Sharing the sound DMA channel

Uploads and streams use the same channel. A stream that finds it taken tries
again at its next call, and when an upload's transfer or another stream's
batch ends: a program that feeds two streams one after the other calls the
second while the first one's transfer runs.
`afx_sample_bank_stream_dma_begin()` waits for a stream's transfers to finish,
so it can take a few milliseconds while a stream plays.

## Formats

PCM16 and AICA ADPCM in its long-stream mode (PCMS 3), where the decoder state
carries over the loop. ADPCM channels must each be encoded as one continuous
stream, from the reset state again after `afx_stream_stop()`.

The software AICA used to decode the data behind the loop's end into the
predictor at every wrap of a PCMS 3 loop. It now decodes the loop's first
sample there. This follows the format's description and has not been compared
with a console.

## Checked on a Dreamcast

`make -C driver stream-check` builds `driver/tests/check_stream.c`, which
passed on a console on 8 December 2026: 8 s of PCM16 stereo with 31 bank
uploads beside it, then 8 s of ADPCM mono, with no underrun. A recording of
the console's HDMI audio shows clean tones of the expected pitch, each part
8.0 s long and its level within 1%, with no phase jump or click. That settles:

- ADPCM across the ring's wrap, on the real chip.
- The one-tick allowance for a late key-on.
- DMA chaining from the interrupt, and uploads while a stream plays.

The PC backend's tests (`driver/host/tests/test_stream.c`) run with DMA that
is immediate, but for one that holds each transfer in flight until the
frame's calls are done, so that two streams share the channel as on a
console.

The firmware starts a stream's channels on the same sample: the NOTEs of one
tick write their key-on bits, and one register write executes them all. It
used to key each channel on by itself, and on a console the second channel of
a stereo stream then began 31 to 34 samples of a 48 kHz recording, some
0.7 ms, after the first. Checked on a console on 10 December 2026 with three
stereo streams of Sonic Adventure, its two opening movies' sound and its
title music: the two channels of each lie on the same sample of the
recording.

## Left for later

- A pause that keeps the position (stop discards what is queued).
- Fading out on underrun instead of repeating the ring.
- The ARM7 reporting each voice's position, in place of computing it.
