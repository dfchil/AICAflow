# ADX decoding

[Documentation](README.md)

`<aicaflow/adx.h>` decodes CRI ADX, the 4-bit ADPCM format of many Dreamcast
games' music and speech, to the planar PCM16 that a
[stream](design/stream-channel.md) takes. It reads a file's header and decodes
its blocks. It opens no file and keeps no buffer: the program reads the data,
from a disc or from memory, and hands whole blocks over.

It decodes the standard encoding (type 3) with 4-bit codes in 18-byte blocks,
mono or stereo. `afx_adx_info()` returns `-AFX_UNSUPPORTED` for the other
encodings, for more than two channels and for encrypted files.

## Playing a file

```c
#include <aicaflow/adx.h>
#include <aicaflow/stream.h>

enum { GROUPS = 32 }; /* 1024 frames a pass */

afx_adx_info_t info;
if (afx_adx_info(file, size, &info)) return;

int16_t k0, k1;
afx_adx_decoder_t decoder;
afx_adx_coefficients(info.cutoff_hz, info.rate_hz, &k0, &k1);
afx_adx_decoder_init(&decoder, info.channels, k0, k1);

afx_stream_t *stream;
afx_stream_open(&(afx_stream_config_t){.channels = info.channels, .rate_hz = info.rate_hz,
                                       .format = AFX_STREAM_PCM16}, &stream);

static int16_t pcm[2][GROUPS * AFX_ADX_BLOCK_FRAMES] __attribute__((aligned(32)));
int16_t *const out[2] = {pcm[0], pcm[1]};
const uint8_t *at = file + info.data_offset;
uint32_t group_bytes = info.channels * AFX_ADX_BLOCK_BYTES;

/* Once a frame, while the stream has room for a pass: */
if (afx_stream_space(stream) >= GROUPS * AFX_ADX_BLOCK_FRAMES) {
    uint32_t done = afx_adx_decode(&decoder, at, GROUPS, out);
    afx_stream_write(stream, (const void *const *)out, done * AFX_ADX_BLOCK_FRAMES);
    at += done * group_bytes;
    if (done < GROUPS) afx_stream_flush(stream); /* The file's last block ends the data. */
}
```

A group is one block for each channel, so a stereo file's data is left and
right blocks in turn. `afx_adx_decode()` stops ahead of a group whose header
ends the data and returns the groups it decoded; pass it only whole groups
that are in memory.

To loop, decode up to `info.loop_end`, then go on from the group that holds
`info.loop_start` with the decoder as it is: that group is
`loop_start / AFX_ADX_BLOCK_FRAMES` groups into the data. Where `loop_start`
is no multiple of `AFX_ADX_BLOCK_FRAMES`, drop the frames ahead of it in that
group.

`afx_adx_info()` needs the whole header, which ends where the data starts.
Given less, it returns `-AFX_BAD_BOUNDS` and sets `info.data_offset` to the
size it needs, so a program reading from a disc can read one sector, ask, and
read more if the header is longer.

## The arithmetic

Each channel keeps its last two samples as *sums*: floats of the sample
shifted up by 16 bits, with the fraction the predictor left. A sample's sum is

1. `scale * step`, where `scale` is the block header's low 13 bits plus 1 and
   `step` is the sample's signed 4-bit code times 65536,
2. plus `c0 * newer`,
3. plus `c1 * older`,

where steps 2 and 3 are fused multiply-adds: each rounds once, in the FPU's
rounding mode. The sum, truncated to 32 bits and saturated, holds the sample
in its high 16 bits. The sum itself, unsaturated, is the next sample's
`newer`.

This is the SH-4's `FMUL`, `FMAC`, `FMAC` and `FTRC`, and what GCC gives CRI's
own float decoder under `-ffp-contract=fast`. A decoder in integers drops the
prediction's fraction at every sample, which the predictor's gain of about 90
at low frequencies turns into a steady offset of some 45 steps; the two are
not bit for bit the same, and neither is wrong.

## On the SH-4

`driver/sh4/src/adx_sh4.s` holds the same sums in assembly. The library calls
it under `-m4-single` and `-m4-single-only` where the data starts on an even
address and

- for stereo, each output starts on a cache line of 32 bytes: the routine
  claims each line with `MOVCA.L` and writes all of it;
- for mono, the output starts on a multiple of 4.

Anything else decodes in C, to the same samples. Outputs aligned to 32 bytes,
as in the example above, take the fast path for both. `-DAFX_ADX_NO_SH4`
builds the C alone.

A program that keeps the predictor's state and reads the block headers itself,
such as a port of a game that runs CRI's middleware, can call the block
decoders directly: `afx_adx_blocks_stereo()` and `afx_adx_blocks_mono()`, or
on the SH-4 `afx_adx_sh4_stereo()` and `afx_adx_sh4_mono()`. Those four need
neither the rest of the library nor the C library: link `adx_decode.c` and
`adx_sh4.s` alone.

## Checks

`make check` runs `driver/tests/test_adx.c` on the host: the header's fields,
the coefficients, sums a hand can follow, saturation, and a signal encoded by
an encoder in the test and decoded beside the format's integer decoder.

`make -C driver adx-check` builds `driver/build/check_adx.elf` for the
console, which decodes random blocks in the assembly and in the C, prints
`AFX_ADX PASS` when samples and sums agree, and prints the time each took. It
passed on a console on 12 December 2026. Stereo and mono decoding in the
assembly gave the C's samples and sums over 200 rounds of random blocks. Both
then decoded 32,000 stereo block pairs, 23.2 s of 44.1 kHz stereo: the
assembly took 67 ms and the C 325 ms. That is about 2.9 ms of CPU time per
second of music in the assembly, or 0.3% of the SH-4, against 14 ms in the C.
The assembly and the C also agree bit for bit in an SH-4 instruction model,
in the test suite of the game port the assembly came from.
