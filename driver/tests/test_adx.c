/* <aicaflow/adx.h> on the host: the header's fields, the coefficients, and
 * the decoding, beside sums worked out by hand, beside the format's integer
 * decoder, and after an encoder written here from the same description. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aicaflow/adx.h"
#include "aicaflow/result.h"

enum { BLOCK = AFX_ADX_BLOCK_BYTES, FRAMES = AFX_ADX_BLOCK_FRAMES, END = 0x8001 };

static void put16(uint8_t *at, uint32_t value) {
    at[0] = (uint8_t)(value >> 8);
    at[1] = (uint8_t)value;
}

static void put32(uint8_t *at, uint32_t value) {
    put16(at, value >> 16);
    put16(at + 2, value);
}

/* A header whose data starts at data, of a version, with its loop fields at loop. */
static void header(uint8_t *file, uint32_t data, uint32_t version, uint32_t loop) {
    memset(file, 0, data);
    put16(file, 0x8000);
    put16(file + 2, data - 4);
    file[4] = 3;
    file[5] = BLOCK;
    file[6] = 4;
    file[7] = 2;
    put32(file + 8, 44100);
    put32(file + 0xc, 123456);
    put16(file + 0x10, 500);
    file[0x12] = (uint8_t)version;
    if (loop) {
        put32(file + loop, 1);
        put32(file + loop + 4, 3200);
        put32(file + loop + 12, 120000);
    }
    memcpy(file + data - 6, "(c)CRI", 6);
}

static void check_info(void) {
    uint8_t file[0x100];
    afx_adx_info_t info;

    header(file, 0x40, 3, 0x18);
    assert(afx_adx_info(file, sizeof file, &info) == 0);
    assert(info.channels == 2 && info.rate_hz == 44100 && info.frames == 123456 && info.cutoff_hz == 500);
    assert(info.data_offset == 0x40 && info.looped && info.loop_start == 3200 && info.loop_end == 120000);

    header(file, 0x80, 4, 0x24);
    assert(afx_adx_info(file, sizeof file, &info) == 0);
    assert(info.data_offset == 0x80 && info.looped && info.loop_start == 3200 && info.loop_end == 120000);

    /* No loop: the flag clear, a header too short to hold the fields, and a version without them. */
    header(file, 0x40, 3, 0);
    assert(afx_adx_info(file, sizeof file, &info) == 0 && !info.looped);
    header(file, 0x24, 3, 0);
    put32(file + 0x18, 1);
    memcpy(file + 0x24 - 6, "(c)CRI", 6);
    assert(afx_adx_info(file, sizeof file, &info) == 0 && !info.looped && info.data_offset == 0x24);
    header(file, 0x40, 5, 0x18);
    assert(afx_adx_info(file, sizeof file, &info) == 0 && !info.looped);

    /* Short of the header: the size to come back with. */
    header(file, 0x40, 3, 0x18);
    assert(afx_adx_info(file, 3, &info) == -AFX_BAD_BOUNDS && info.data_offset == 0);
    assert(afx_adx_info(file, 0x3f, &info) == -AFX_BAD_BOUNDS && info.data_offset == 0x40);
    assert(afx_adx_info(file, 0x40, &info) == 0);

    file[0] = 0x7f;
    assert(afx_adx_info(file, sizeof file, &info) == -AFX_BAD_FORMAT);
    header(file, 0x40, 3, 0);
    file[0x3a] = 'x';
    assert(afx_adx_info(file, sizeof file, &info) == -AFX_BAD_FORMAT);
    header(file, 0x40, 3, 0);
    put32(file + 8, 0);
    assert(afx_adx_info(file, sizeof file, &info) == -AFX_BAD_FORMAT);

    static const struct { uint32_t at; uint8_t value; } unsupported[] = {
        {4, 2}, {4, 4}, {4, 0x10}, {5, 16}, {6, 8}, {7, 0}, {7, 3}, {0x13, 8}, {0x13, 9},
    };
    for (size_t i = 0; i < sizeof unsupported / sizeof *unsupported; ++i) {
        header(file, 0x40, 3, 0);
        file[unsupported[i].at] = unsupported[i].value;
        assert(afx_adx_info(file, sizeof file, &info) == -AFX_UNSUPPORTED);
    }
}

static int32_t code_of(uint32_t nibble) {
    return (int32_t)(nibble ^ 8) - 8;
}

static int32_t clamp16(int32_t x) {
    return x < -32768 ? -32768 : x > 32767 ? 32767 : x;
}

/* The format's decoder in integers, one block: a sample is its code times
 * the scale plus the prediction, and the history keeps the clamped sample. */
static void integer_block(const uint8_t *block, int32_t k0, int32_t k1, int32_t history[2], int16_t *out) {
    int32_t scale = (int32_t)(((uint32_t)block[0] << 8 | block[1]) & 0x1fff) + 1;
    for (uint32_t i = 0; i < FRAMES; ++i) {
        uint32_t byte = block[2 + i / 2];
        int32_t code = code_of(i & 1 ? byte & 15 : byte >> 4);
        int32_t x = clamp16(code * scale + ((k0 * history[0] + k1 * history[1]) >> 12));
        history[1] = history[0];
        history[0] = x;
        out[i] = (int16_t)x;
    }
}

/* Encodes one block of source: the smallest scale whose codes reach the
 * largest residual, then each code against the history the decoder will have. */
static void encode_block(const int16_t *source, int32_t k0, int32_t k1, int32_t history[2], uint8_t *block) {
    int32_t estimate[2] = {history[0], history[1]}, largest = 0;
    for (uint32_t i = 0; i < FRAMES; ++i) {
        int32_t residual = source[i] - ((k0 * estimate[0] + k1 * estimate[1]) >> 12);
        if (abs(residual) > largest) largest = abs(residual);
        estimate[1] = estimate[0];
        estimate[0] = source[i];
    }
    int32_t scale = largest / 7 + 1;
    if (scale > 0x2000) scale = 0x2000;
    put16(block, (uint32_t)scale - 1);
    memset(block + 2, 0, BLOCK - 2);
    for (uint32_t i = 0; i < FRAMES; ++i) {
        int32_t predicted = (k0 * history[0] + k1 * history[1]) >> 12;
        int32_t code = (int32_t)lround((double)(source[i] - predicted) / scale);
        code = code < -8 ? -8 : code > 7 ? 7 : code;
        block[2 + i / 2] |= (uint8_t)((code & 15) << (i & 1 ? 0 : 4));
        history[1] = history[0];
        history[0] = clamp16(code * scale + predicted);
    }
}

/* Sums a hand can follow. With both coefficients 0 a sample is its code
 * times the scale; with c0 = 1 the samples add up. Both saturate. */
static void check_exact(void) {
    uint8_t block[BLOCK];
    int16_t out[FRAMES];
    afx_adx_decoder_t decoder;
    int16_t *const outs[1] = {out};

    put16(block, 0x6000 | (300 - 1)); /* The two spare bits are not the scale's. */
    for (uint32_t i = 0; i < 16; ++i) block[2 + i] = (uint8_t)(i << 4 | (15 - i));
    afx_adx_decoder_init(&decoder, 1, 0, 0);
    assert(afx_adx_decode(&decoder, block, 1, outs) == 1);
    for (uint32_t i = 0; i < 16; ++i)
        assert(out[2 * i] == code_of(i) * 300 && out[2 * i + 1] == code_of(15 - i) * 300);

    put16(block, 0x2000 - 1);
    memset(block + 2, 0x78, BLOCK - 2);
    assert(afx_adx_decode(&decoder, block, 1, outs) == 1);
    for (uint32_t i = 0; i < FRAMES; ++i) assert(out[i] == (i & 1 ? -32768 : 32767));

    put16(block, 100 - 1);
    memset(block + 2, 0x7f, BLOCK - 2); /* +7, -1, ... */
    afx_adx_decoder_init(&decoder, 1, 4096, 0);
    assert(afx_adx_decode(&decoder, block, 1, outs) == 1);
    for (uint32_t i = 0; i < FRAMES; ++i) assert(out[i] == (int32_t)(i / 2) * 600 + (i & 1 ? 600 : 700));
    assert(decoder.sums[0][0] == 9600.0f * 65536.0f && decoder.sums[0][1] == 9700.0f * 65536.0f);
    /* Past the range the sample stays at its end, and the sum goes on. */
    put16(block, 0x2000 - 1);
    memset(block + 2, 0x77, BLOCK - 2);
    assert(afx_adx_decode(&decoder, block, 1, outs) == 1);
    assert(out[0] == 32767 && out[FRAMES - 1] == 32767);
    assert(decoder.sums[0][0] == (9600.0f + 32.0f * 7.0f * 8192.0f) * 65536.0f);

    /* A decoder of no channels, or of too many, decodes nothing. */
    afx_adx_decoder_init(&decoder, 0, 0, 0);
    assert(afx_adx_decode(&decoder, block, 1, outs) == 0);
    afx_adx_decoder_init(&decoder, 3, 0, 0);
    assert(afx_adx_decode(&decoder, block, 1, outs) == 0);
}

enum { GROUPS = 40, TOTAL = GROUPS * FRAMES };

static void check_signal(void) {
    static int16_t source[2][TOTAL], decoded[2][TOTAL + 1], reference[2][TOTAL], apart[2][TOTAL + 1];
    /* One byte ahead, so that the data can start on an odd address. */
    static uint8_t storage[1 + (GROUPS + 1) * 2 * BLOCK];
    uint8_t *data = storage + 1;
    int16_t k0, k1;

    afx_adx_coefficients(500, 44100, &k0, &k1);
    assert(k0 == 7334 && k1 == -3283);
    afx_adx_coefficients(500, 22050, &k0, &k1);
    assert(k0 == 6569 && k1 == -2634);
    afx_adx_coefficients(500, 44100, &k0, &k1);

    for (uint32_t i = 0; i < TOTAL; ++i) {
        double t = (double)i / 44100.0;
        source[0][i] = (int16_t)lround(9000.0 * sin(6.283185307 * 440.0 * t) + 3000.0 * sin(6.283185307 * 3520.0 * t));
        source[1][i] = (int16_t)lround(12000.0 * sin(6.283185307 * 97.0 * t) * cos(6.283185307 * 3.0 * t));
    }
    for (uint32_t channel = 0; channel < 2; ++channel) {
        int32_t encoder[2] = {0, 0}, integer[2] = {0, 0};
        for (uint32_t group = 0; group < GROUPS; ++group) {
            uint8_t *block = data + (group * 2 + channel) * BLOCK;
            encode_block(source[channel] + group * FRAMES, k0, k1, encoder, block);
            integer_block(block, k0, k1, integer, reference[channel] + group * FRAMES);
        }
    }
    /* The block that ends a file, and one the decoder must not reach. */
    put16(data + GROUPS * 2 * BLOCK, END);
    memset(data + GROUPS * 2 * BLOCK + 2, 0xee, 2 * BLOCK - 2);

    afx_adx_decoder_t decoder;
    int16_t *const outs[2] = {decoded[0], decoded[1]};
    decoded[0][TOTAL] = decoded[1][TOTAL] = 0x5a5a;
    afx_adx_decoder_init(&decoder, 2, k0, k1);
    assert(afx_adx_decode(&decoder, data, GROUPS + 1, outs) == GROUPS);
    assert(decoded[0][TOTAL] == 0x5a5a && decoded[1][TOTAL] == 0x5a5a);
    assert(afx_adx_decode(&decoder, data + GROUPS * 2 * BLOCK, 1, outs) == 0);

    /* The float decoder keeps the prediction's fraction, which the integer
     * one drops, half a step a sample on average. The predictor passes a
     * steady input on 1 / (1 - c0 - c1) times over, about 90 times, so the
     * two settle some 45 steps apart. Both stay within the codes' reach of
     * the source. */
    int32_t from_integer = 0, from_source = 0;
    for (uint32_t channel = 0; channel < 2; ++channel)
        for (uint32_t i = 0; i < TOTAL; ++i) {
            int32_t a = abs(decoded[channel][i] - reference[channel][i]);
            int32_t b = abs(decoded[channel][i] - source[channel][i]);
            if (a > from_integer) from_integer = a;
            if (b > from_source) from_source = b;
        }
    printf("adx: at most %d from the integer decoder, %d from the source\n", from_integer, from_source);
    assert(from_integer <= 100 && from_source <= 400);

    /* In pieces, with the state kept between calls: the same samples. */
    int16_t *pieces[2] = {apart[0], apart[1]};
    afx_adx_decoder_init(&decoder, 2, k0, k1);
    for (uint32_t group = 0, step = 1; group < GROUPS; group += step, step = step % 5 + 1) {
        uint32_t count = group + step > GROUPS ? GROUPS - group : step;
        int16_t *const at[2] = {pieces[0] + group * FRAMES, pieces[1] + group * FRAMES};
        assert(afx_adx_decode(&decoder, data + group * 2 * BLOCK, count, at) == count);
    }
    assert(!memcmp(apart[0], decoded[0], sizeof decoded[0] - 2) && !memcmp(apart[1], decoded[1], sizeof decoded[1] - 2));

    /* Each channel alone, by its stride, to outputs 2 bytes on, and the pair
     * by afx_adx_blocks_stereo(): the same samples and sums. */
    for (uint32_t channel = 0; channel < 2; ++channel) {
        float sums[4] = {0, 0, decoder.c0, decoder.c1};
        afx_adx_blocks_mono(data + channel * BLOCK, GROUPS, apart[channel] + 1, sums, 2 * BLOCK);
        assert(!memcmp(apart[channel] + 1, decoded[channel], TOTAL * 2));
        assert(sums[0] == decoder.sums[channel][0] && sums[1] == decoder.sums[channel][1]);
    }
    float sums[6] = {0, 0, 0, 0, decoder.c0, decoder.c1};
    afx_adx_blocks_stereo(data, GROUPS, apart[0], apart[1], sums);
    assert(!memcmp(apart[0], decoded[0], TOTAL * 2) && !memcmp(apart[1], decoded[1], TOTAL * 2));
    assert(!memcmp(sums, decoder.sums, 4 * sizeof(float)));
    afx_adx_blocks_stereo(data, 0, NULL, NULL, sums);
    afx_adx_blocks_mono(data, 0, NULL, sums, BLOCK);

    /* A mono file is the left channel's blocks one after another. */
    static uint8_t mono[GROUPS * BLOCK];
    for (uint32_t group = 0; group < GROUPS; ++group) memcpy(mono + group * BLOCK, data + group * 2 * BLOCK, BLOCK);
    int16_t *const one[1] = {apart[0]};
    afx_adx_decoder_init(&decoder, 1, k0, k1);
    assert(afx_adx_decode(&decoder, mono, GROUPS, one) == GROUPS);
    assert(!memcmp(apart[0], decoded[0], TOTAL * 2));
}

int main(void) {
    check_info();
    check_exact();
    check_signal();
    puts("adx checks passed");
    return 0;
}
