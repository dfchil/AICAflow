/* CRI ADX's decoding: the sums in C, and the choice between them and the
 * SH-4's assembly (adx_sh4.s). Nothing here calls the C library. See
 * <aicaflow/adx.h> for the arithmetic both keep to. */
#include <aicaflow/adx.h>

enum {
    HEADER_BYTES = 2,
    HEADER_END = 0x8000, /* A block with this set ends the data. */
    HEADER_SCALE = 0x1fff, /* The block's scale, less 1. */
    COEFFICIENT_BITS = 12,
    CACHE_LINE = 32
};

static uint32_t header(const uint8_t *block) {
    return (uint32_t)block[0] << 8 | block[1];
}

/* A sum's sample. The SH-4's FTRC saturates; C's conversion of a float out
 * of range is undefined, so the ends are spelt out. */
static int16_t sample(float sum) {
    int32_t whole = sum >= 2147483648.0f ? INT32_MAX : sum <= -2147483648.0f ? INT32_MIN : (int32_t)sum;
    return (int16_t)(whole >> 16);
}

/* One code's sum. The builtin is a fused multiply-add wherever the target
 * has one, and the C library's fmaf elsewhere: either rounds once. */
static inline float predict(float scale, int32_t code, float c0, float c1, float newer, float older) {
    float sum = scale * (float)(((code ^ 8) - 8) * 65536);
    sum = __builtin_fmaf(c0, newer, sum);
    return __builtin_fmaf(c1, older, sum);
}

static void blocks_c(const uint8_t *in, uint32_t blocks, int16_t *out, float sums[4], uint32_t stride) {
    float newer = sums[0], older = sums[1], c0 = sums[2], c1 = sums[3];
    for (; blocks; --blocks, in += stride) {
        float scale = (float)((header(in) & HEADER_SCALE) + 1);
        for (uint32_t i = HEADER_BYTES; i < AFX_ADX_BLOCK_BYTES; ++i) {
            float first = predict(scale, in[i] >> 4, c0, c1, newer, older);
            float second = predict(scale, in[i] & 15, c0, c1, first, newer);
            *out++ = sample(first);
            *out++ = sample(second);
            older = first;
            newer = second;
        }
    }
    sums[0] = newer;
    sums[1] = older;
}

void afx_adx_blocks_mono(const void *data, uint32_t blocks, int16_t *out, float sums[4], uint32_t stride) {
    if (!blocks) return;
#ifdef AFX_ADX_SH4
    if (!(((uintptr_t)data | stride) & 1) && !((uintptr_t)out & 3) && blocks <= INT32_MAX) {
        afx_adx_sh4_mono(data, (int32_t)blocks, out, sums, (int32_t)stride);
        return;
    }
#endif
    blocks_c(data, blocks, out, sums, stride);
}

void afx_adx_blocks_stereo(const void *data, uint32_t pairs, int16_t *left, int16_t *right, float sums[6]) {
    if (!pairs) return;
#ifdef AFX_ADX_SH4
    if (!((uintptr_t)data & 1) && !(((uintptr_t)left | (uintptr_t)right) & (CACHE_LINE - 1)) && pairs <= INT32_MAX) {
        afx_adx_sh4_stereo(data, (int32_t)pairs, left, right, sums);
        return;
    }
#endif
    const uint8_t *in = data;
    float channel[2][4] = {{sums[0], sums[1], sums[4], sums[5]}, {sums[2], sums[3], sums[4], sums[5]}};
    afx_adx_blocks_mono(in, pairs, left, channel[0], 2 * AFX_ADX_BLOCK_BYTES);
    afx_adx_blocks_mono(in + AFX_ADX_BLOCK_BYTES, pairs, right, channel[1], 2 * AFX_ADX_BLOCK_BYTES);
    sums[0] = channel[0][0];
    sums[1] = channel[0][1];
    sums[2] = channel[1][0];
    sums[3] = channel[1][1];
}

void afx_adx_decoder_init(afx_adx_decoder_t *decoder, uint32_t channels, int16_t k0, int16_t k1) {
    *decoder = (afx_adx_decoder_t){
        .c0 = (float)k0 / (float)(1 << COEFFICIENT_BITS),
        .c1 = (float)k1 / (float)(1 << COEFFICIENT_BITS),
        .channels = channels >= 1 && channels <= AFX_ADX_MAX_CHANNELS ? channels : 0,
    };
}

uint32_t afx_adx_decode(afx_adx_decoder_t *decoder, const void *data, uint32_t groups, int16_t *const out[]) {
    const uint8_t *in = data;
    uint32_t channels = decoder->channels, whole = 0;
    if (!channels) return 0;
    for (; whole < groups; ++whole) {
        const uint8_t *group = in + (size_t)whole * channels * AFX_ADX_BLOCK_BYTES;
        uint32_t ends = 0;
        for (uint32_t channel = 0; channel < channels; ++channel)
            ends |= header(group + channel * AFX_ADX_BLOCK_BYTES);
        if (ends & HEADER_END) break;
    }
    if (channels == 2) {
        float sums[6] = {decoder->sums[0][0], decoder->sums[0][1], decoder->sums[1][0], decoder->sums[1][1],
                         decoder->c0, decoder->c1};
        afx_adx_blocks_stereo(in, whole, out[0], out[1], sums);
        decoder->sums[0][0] = sums[0];
        decoder->sums[0][1] = sums[1];
        decoder->sums[1][0] = sums[2];
        decoder->sums[1][1] = sums[3];
    } else {
        float sums[4] = {decoder->sums[0][0], decoder->sums[0][1], decoder->c0, decoder->c1};
        afx_adx_blocks_mono(in, whole, out[0], sums, AFX_ADX_BLOCK_BYTES);
        decoder->sums[0][0] = sums[0];
        decoder->sums[0][1] = sums[1];
    }
    return whole;
}
