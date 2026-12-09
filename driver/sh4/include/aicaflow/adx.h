/* CRI ADX: 4-bit ADPCM with a fixed second-order predictor, in blocks of 18
 * bytes that hold 32 samples of one channel. This reads a file's header and
 * decodes its blocks to planar PCM16, the form afx_stream_write() takes.
 * It opens no file and keeps no buffer: the program reads the data, from a
 * disc or from memory, and hands whole blocks over.
 *
 *     afx_adx_info_t info;
 *     afx_adx_decoder_t decoder;
 *     int16_t k0, k1;
 *     afx_adx_info(file, size, &info);
 *     afx_adx_coefficients(info.cutoff_hz, info.rate_hz, &k0, &k1);
 *     afx_adx_decoder_init(&decoder, info.channels, k0, k1);
 *     done = afx_adx_decode(&decoder, file + info.data_offset, groups, pcm);
 *     afx_stream_write(stream, (const void *const *)pcm, done * AFX_ADX_BLOCK_FRAMES);
 *
 * On the SH-4 the decoding runs in assembly (src/adx_sh4.s) where the data
 * and the outputs lie where the assembly needs them, and in C otherwise.
 * Both give the same samples. See docs/adx.md. */
#ifndef AICAFLOW_ADX_H
#define AICAFLOW_ADX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AFX_ADX_MAX_CHANNELS 2u
/* One channel's block: a 2-byte header, then 16 bytes of two codes each. */
#define AFX_ADX_BLOCK_BYTES 18u
#define AFX_ADX_BLOCK_FRAMES 32u

typedef struct {
    uint32_t channels; /* 1 or 2. */
    uint32_t rate_hz;
    uint32_t frames; /* Frames in the whole file. */
    uint32_t data_offset; /* The first block's offset in the file. */
    uint32_t cutoff_hz; /* The predictor's high-pass cutoff; see afx_adx_coefficients(). */
    bool looped;
    uint32_t loop_start, loop_end; /* In frames; the loop plays [loop_start, loop_end). */
} afx_adx_info_t;

/* Reads the header at the start of an ADX file, of which size bytes are at
 * hand. Returns 0, -AFX_BAD_FORMAT for what is no ADX header, -AFX_UNSUPPORTED
 * for an ADX file this does not decode (an encoding other than the standard
 * one, more than two channels, or encrypted data), or -AFX_BAD_BOUNDS where
 * size is short of the header: info->data_offset is then the size to come
 * back with, if size was at least 4, and 0 otherwise. */
int afx_adx_info(const void *file, size_t size, afx_adx_info_t *info);

/* The predictor's two coefficients for a cutoff and a sample rate, with 12
 * bits of fraction: 4096 stands for 1. Needs the C library's cos and sqrt. */
void afx_adx_coefficients(uint32_t cutoff_hz, uint32_t rate_hz, int16_t *k0, int16_t *k1);

/* A decoder's state between calls. Each channel keeps its last two samples
 * as sums: floats of the sample shifted up by 16 bits, with the fraction the
 * predictor left. */
typedef struct {
    float sums[AFX_ADX_MAX_CHANNELS][2]; /* Newer, then older. */
    float c0, c1;
    uint32_t channels;
} afx_adx_decoder_t;

/* Starts a decoder from silence. channels is 1 or 2; any other count leaves
 * a decoder that decodes nothing. */
void afx_adx_decoder_init(afx_adx_decoder_t *decoder, uint32_t channels, int16_t k0, int16_t k1);

/* Decodes up to groups groups of blocks from data to out[0..channels-1],
 * AFX_ADX_BLOCK_FRAMES samples a group to each. A group is one block for each
 * channel in turn, AFX_ADX_BLOCK_BYTES * channels bytes. Returns the groups
 * decoded: fewer than groups where a block's header ends the data, which the
 * file's last block does, and that group and those after it are left alone.
 * Each output starts on an even address. */
uint32_t afx_adx_decode(afx_adx_decoder_t *decoder, const void *data, uint32_t groups, int16_t *const out[]);

/* The decoding itself, for a program that keeps the state and reads the
 * headers itself, such as one that runs CRI's own middleware. Neither checks
 * a header for the end of the data.
 *
 * A sample's sum is scale * step, then += c0 * newer, then += c1 * older,
 * each product and its sum rounded once (a fused multiply-add), in the
 * FPU's rounding mode. scale is the header's low 13 bits plus 1, and step
 * the sample's signed 4-bit code times 65536. The sum, truncated to 32
 * bits and saturated, gives the sample in its high 16 bits. The sum itself
 * is kept, unsaturated, as the next sample's newer.
 *
 * afx_adx_blocks_stereo() decodes pairs of blocks, left then right. sums
 * holds the left channel's newer and older, the right's, then c0 and c1.
 * afx_adx_blocks_mono() decodes blocks of one channel, stride bytes apart:
 * AFX_ADX_BLOCK_BYTES for a mono file, twice that for one channel of a stereo
 * file. sums holds newer and older, then c0 and c1. Both write the new newer
 * and older back. */
void afx_adx_blocks_stereo(const void *data, uint32_t pairs, int16_t *left, int16_t *right, float sums[6]);
void afx_adx_blocks_mono(const void *data, uint32_t blocks, int16_t *out, float sums[4], uint32_t stride);

/* GCC's SH-4 targets that call a function with FPSCR.PR and SZ clear,
 * -m4-single and -m4-single-only, which the assembly needs. Define
 * AFX_ADX_NO_SH4 to decode in C alone. */
#if (defined(__SH4_SINGLE__) || defined(__SH4_SINGLE_ONLY__)) && !defined(AFX_ADX_NO_SH4)
#define AFX_ADX_SH4 1
/* The same in SH-4 assembly, which afx_adx_blocks_stereo() and _mono() call
 * where they can. data starts on an even address. afx_adx_sh4_stereo() needs each output to start on a cache line of 32
 * bytes, in memory the data cache holds: it claims each line with MOVCA.L
 * and writes all of it. afx_adx_sh4_mono() needs out on a multiple of 4. */
void afx_adx_sh4_stereo(const void *data, int32_t pairs, int16_t *left, int16_t *right, float sums[6]);
void afx_adx_sh4_mono(const void *data, int32_t blocks, int16_t *out, float sums[4], int32_t stride);
#endif

#ifdef __cplusplus
}
#endif

#endif
