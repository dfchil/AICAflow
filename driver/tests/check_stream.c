/* Stream channels, to listen to as well as to read: eight seconds of PCM16
 * stereo (441 Hz left, 882 Hz right) with bank uploads beside it, then eight
 * seconds of ADPCM mono (441 Hz). Both tones are steady: a click, a gap or a
 * drift in level or pitch is a fault the printed counts may not show. */
#include <kos.h>
#include <aicaflow/bank.h>
#include <aicaflow/host.h>
#include <aicaflow/stream.h>
#include <stdio.h>

static const uint8_t firmware[] = {
#embed "../../firmware/aicaflow.drv"
};
static const uint8_t bank_file[] = {
#embed "../build/long.afb"
};

enum { CHUNK = 1024, SECONDS = 8 };

/* A sine of 100 or 50 frames to the period, without libm. */
static int16_t tone(uint32_t frame, uint32_t period) {
    int32_t x = (int32_t)(frame % period) * 4000 / (int32_t)period; /* 0..3999 */
    int32_t half = x % 2000, y = half * (2000 - half) / 125; /* parabola, peak 8000 */
    return (int16_t)(x < 2000 ? y : -y);
}

typedef struct { int32_t signal, quant; } adpcm_t;
static uint8_t adpcm_encode(adpcm_t *state, int32_t sample) {
    static const int32_t table[8] = {230, 230, 230, 230, 307, 409, 512, 614};
    int32_t diff = sample - state->signal;
    uint8_t code = diff < 0 ? 8 : 0;
    int32_t magnitude = (diff < 0 ? -diff : diff) * 4 / state->quant;
    code |= (uint8_t)(magnitude > 7 ? 7 : magnitude);
    int32_t x = state->quant * ((code & 7) * 2 + 1) / 8;
    x = state->signal + (code & 8 ? -x : x);
    state->signal = x < -32768 ? -32768 : x > 32767 ? 32767 : x;
    int32_t quant = (state->quant * table[code & 7]) >> 8;
    state->quant = quant < 0x7f ? 0x7f : quant > 0x6000 ? 0x6000 : quant;
    return code;
}

static int play(uint32_t format, uint32_t channels, uint32_t rate) {
    static int16_t pcm[2][CHUNK];
    static uint8_t packed[CHUNK / 2];
    adpcm_t encoder = { 0, 0x7f };
    afx_stream_config_t config = { .channels = channels, .rate_hz = rate, .format = format };
    afx_stream_t *stream;
    int failures = 0, result = afx_stream_open(&config, &stream);
    if (result) {
        printf("AFX_STREAM FAIL open=%d\n", result);
        return 1;
    }
    uint32_t period = rate / 441u, frame = 0, uploads = 0;
    uint64_t end = 0, report = 0, upload = 0;
    for (;;) {
        while (afx_stream_space(stream) >= CHUNK) {
            const void *data[2] = { pcm[0], pcm[1] };
            for (uint32_t i = 0; i < CHUNK; ++i) {
                pcm[0][i] = tone(frame + i, period);
                pcm[1][i] = tone(frame + i, period / 2u);
            }
            if (format == AFX_STREAM_ADPCM) {
                for (uint32_t i = 0; i < CHUNK; i += 2) {
                    uint8_t low = adpcm_encode(&encoder, pcm[0][i]);
                    packed[i / 2] = (uint8_t)(low | adpcm_encode(&encoder, pcm[0][i + 1]) << 4);
                }
                data[0] = packed;
            }
            if (afx_stream_write(stream, data, CHUNK) != CHUNK) {
                printf("AFX_STREAM FAIL write at frame %lu\n", (unsigned long)frame);
                ++failures;
            }
            frame += CHUNK;
        }
        (void)afx_stream_poll(stream);
        if (!end) {
            if ((result = afx_stream_start(stream))) {
                printf("AFX_STREAM FAIL start=%d\n", result);
                ++failures;
                break;
            }
            end = timer_ms_gettime64() + SECONDS * 1000u;
        }
        uint64_t now = timer_ms_gettime64();
        if (now >= end) break;
        if (format == AFX_STREAM_PCM16 && now >= upload) {
            afx_bank_t bank = {0};
            result = afx_bank_load_memory(&bank, bank_file, sizeof(bank_file));
            if (result || (result = afx_bank_release(&bank))) {
                printf("AFX_STREAM FAIL upload=%d\n", result);
                ++failures;
            } else {
                ++uploads;
            }
            upload = now + 250u;
        }
        if (now >= report) {
            printf("AFX_STREAM played=%lu queued=%lu underruns=%lu uploads=%lu\n",
                   (unsigned long)afx_stream_played(stream), (unsigned long)afx_stream_queued(stream),
                   (unsigned long)afx_stream_underruns(stream), (unsigned long)uploads);
            report = now + 1000u;
        }
        thd_sleep(16);
    }
    /* Eight seconds by the SH-4's clock are rate * 8 frames by the AICA's. */
    uint64_t played = afx_stream_played(stream);
    printf("AFX_STREAM end played=%lu expected=%lu underruns=%lu uploads=%lu\n", (unsigned long)played,
           (unsigned long)(rate * SECONDS), (unsigned long)afx_stream_underruns(stream), (unsigned long)uploads);
    if (played < rate * (SECONDS * 1000u - 100u) / 1000u || played > rate * (SECONDS * 1000u + 100u) / 1000u) {
        printf("AFX_STREAM FAIL played %lu, not within 100 ms of %lu\n", (unsigned long)played,
               (unsigned long)(rate * SECONDS));
        ++failures;
    }
    if (afx_stream_underruns(stream)) {
        printf("AFX_STREAM FAIL underruns\n");
        ++failures;
    }
    if ((result = afx_stream_close(stream))) {
        printf("AFX_STREAM FAIL close=%d\n", result);
        ++failures;
    }
    return failures;
}

int main(int, char **) {
    int result = afx_init(firmware, sizeof(firmware));
    if (result) {
        printf("AFX_STREAM FAIL init=%d\n", result);
        return 1;
    }
    puts("AFX_STREAM pcm16 stereo 44100");
    int failures = play(AFX_STREAM_PCM16, 2, 44100);
    thd_sleep(500);
    puts("AFX_STREAM adpcm mono 22050");
    failures += play(AFX_STREAM_ADPCM, 1, 22050);
    afx_shutdown();
    printf("AFX_STREAM %s (%d failures)\n", failures ? "FAIL" : "PASS", failures);
    return failures != 0;
}
