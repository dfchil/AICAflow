/* ADX's decoding on the console: the assembly (sh4/src/adx_sh4.s) beside the
 * C it stands in for, over blocks of every scale, for the same samples and
 * sums, and the time each takes. The C is adx_decode.c built here a second
 * time, without the assembly, under other names. */
#include <kos.h>
#include <stdio.h>
#include <string.h>

#define AFX_ADX_NO_SH4
#define afx_adx_blocks_stereo reference_stereo
#define afx_adx_blocks_mono reference_mono
#define afx_adx_decoder_init reference_init
#define afx_adx_decode reference_decode
#include "../sh4/src/adx_decode.c"
#undef afx_adx_blocks_stereo
#undef afx_adx_blocks_mono
#undef afx_adx_decoder_init
#undef afx_adx_decode

/* The library's own, which the header declared under the reference's names. */
void afx_adx_decoder_init(afx_adx_decoder_t *decoder, uint32_t channels, int16_t k0, int16_t k1);
uint32_t afx_adx_decode(afx_adx_decoder_t *decoder, const void *data, uint32_t groups, int16_t *const out[]);
void afx_adx_sh4_stereo(const void *data, int32_t pairs, int16_t *left, int16_t *right, float sums[6]);
void afx_adx_sh4_mono(const void *data, int32_t blocks, int16_t *out, float sums[4], int32_t stride);

enum { PAIRS = 64, FRAMES = PAIRS * AFX_ADX_BLOCK_FRAMES, ROUNDS = 200, TIMED = 500 };

static uint8_t data[PAIRS * 2 * AFX_ADX_BLOCK_BYTES] __attribute__((aligned(32)));
/* Two bytes more than the samples, so that an output can start 2 bytes on. */
static int16_t fast[2][FRAMES + 16] __attribute__((aligned(32)));
static int16_t plain[2][FRAMES + 16] __attribute__((aligned(32)));
static uint32_t seed = 1;

static uint32_t rolled(void) {
    seed = seed * 1664525u + 1013904223u;
    return seed >> 8;
}

static void fill(uint32_t limit) {
    for (uint32_t block = 0; block < PAIRS * 2; ++block) {
        uint8_t *at = data + block * AFX_ADX_BLOCK_BYTES;
        uint32_t scale = rolled() % limit | (rolled() & 0x6000);
        at[0] = (uint8_t)(scale >> 8);
        at[1] = (uint8_t)scale;
        for (uint32_t i = 2; i < AFX_ADX_BLOCK_BYTES; ++i) at[i] = (uint8_t)rolled();
    }
}

static int failures;

static void same(const char *what, uint32_t round, const void *a, const void *b, size_t bytes) {
    if (!memcmp(a, b, bytes)) return;
    if (++failures <= 8) printf("AFX_ADX FAIL %s, round %lu\n", what, (unsigned long)round);
}

int main(int, char **) {
    static const int16_t coefficients[][2] = {{7334, -3283}, {7400, -3342}, {6569, -2634}, {0, 0}};

    for (uint32_t round = 0; round < ROUNDS; ++round) {
        const int16_t *k = coefficients[round % 4];
        float c0 = (float)k[0] / 4096.0f, c1 = (float)k[1] / 4096.0f;
        float start[4];
        for (uint32_t i = 0; i < 4; ++i) start[i] = (float)((int32_t)(rolled() & 0xffff) - 0x8000) * 65536.0f;
        fill(round & 1 ? 0x2000 : 0x200);

        float a[6] = {start[0], start[1], start[2], start[3], c0, c1};
        float b[6] = {start[0], start[1], start[2], start[3], c0, c1};
        afx_adx_sh4_stereo(data, PAIRS, fast[0], fast[1], a);
        reference_stereo(data, PAIRS, plain[0], plain[1], b);
        same("stereo samples, left", round, fast[0], plain[0], FRAMES * 2);
        same("stereo samples, right", round, fast[1], plain[1], FRAMES * 2);
        same("stereo sums", round, a, b, sizeof a);

        for (uint32_t channel = 0; channel < 2; ++channel) {
            float m[4] = {start[2 * channel], start[2 * channel + 1], c0, c1};
            afx_adx_sh4_mono(data + channel * AFX_ADX_BLOCK_BYTES, PAIRS, fast[channel], m, 2 * AFX_ADX_BLOCK_BYTES);
            same("mono samples", round, fast[channel], plain[channel], FRAMES * 2);
            same("mono sums", round, m, b + 2 * channel, 2 * sizeof(float));
        }

        /* The library's own entry, with outputs the assembly takes and with
         * outputs 2 bytes on, which only the C takes. */
        afx_adx_decoder_t decoder, apart;
        int16_t *const on[2] = {fast[0], fast[1]}, *const off[2] = {plain[0] + 1, plain[1] + 1};
        afx_adx_decoder_init(&decoder, 2, k[0], k[1]);
        afx_adx_decoder_init(&apart, 2, k[0], k[1]);
        if (afx_adx_decode(&decoder, data, PAIRS, on) != PAIRS || afx_adx_decode(&apart, data, PAIRS, off) != PAIRS)
            same("the groups decoded", round, "a", "b", 1);
        same("the library's samples, left", round, on[0], off[0], FRAMES * 2);
        same("the library's samples, right", round, on[1], off[1], FRAMES * 2);
        same("the library's sums", round, decoder.sums, apart.sums, sizeof decoder.sums);
    }

    fill(0x200);
    float sums[6] = {0, 0, 0, 0, 7334.0f / 4096.0f, -3283.0f / 4096.0f};
    uint64_t began = timer_us_gettime64();
    for (uint32_t i = 0; i < TIMED; ++i) afx_adx_sh4_stereo(data, PAIRS, fast[0], fast[1], sums);
    uint64_t assembly = timer_us_gettime64() - began;
    began = timer_us_gettime64();
    for (uint32_t i = 0; i < TIMED; ++i) reference_stereo(data, PAIRS, plain[0], plain[1], sums);
    uint64_t c = timer_us_gettime64() - began;
    /* One second of 44.1 kHz stereo is 1378 pairs. */
    printf("AFX_ADX stereo: %lu us in assembly and %lu us in C for %lu pairs\n", (unsigned long)assembly,
           (unsigned long)c, (unsigned long)(TIMED * PAIRS));

    puts(failures ? "AFX_ADX FAIL" : "AFX_ADX PASS");
    return failures != 0;
}
