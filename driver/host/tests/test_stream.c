/* Stream channels on the software AICA: a periodic signal written through a
 * small ring comes out periodic, so any gap, repeat or overwritten block shows. */
#include "kos.h"

#include <aicaflow/bank.h>
#include <aicaflow/host.h>
#include <aicaflow/host_audio.h>
#include <aicaflow/stream.h>

#include <assert.h>
#include <math.h>
#include <stdalign.h>
#include <stdlib.h>
#include <string.h>

alignas(32) static const unsigned char firmware[] = {
#embed "../../../firmware/aicaflow.drv"
};
alignas(32) static const unsigned char bank_file[] = {
#embed "../../build/long.afb"
};

void afx_host_settle(void);

enum { RATE = 44100, VIDEO_FRAME = 735, MAX_OUT = 4 * RATE };
static int16_t out[2 * MAX_OUT];
static uint32_t out_frames;

static void render(uint32_t frames) {
    assert(out_frames + frames <= MAX_OUT);
    while (frames) {
        uint32_t n = frames < 64 ? frames : 64;
        afx_host_audio_render(out + 2u * out_frames, n);
        afx_host_settle();
        out_frames += n;
        frames -= n;
    }
}

/* RMS of one output side over [from, to), and of its difference from itself
 * period samples earlier. */
static void measure(uint32_t side, uint32_t from, uint32_t to, uint32_t period,
                    double *level, double *change) {
    double sum = 0, diff = 0;
    for (uint32_t i = from; i < to; ++i) {
        double a = out[2u * i + side], b = out[2u * (i - period) + side];
        sum += a * a;
        diff += (a - b) * (a - b);
    }
    *level = sqrt(sum / (to - from));
    *change = sqrt(diff / (to - from));
}

/* The AICA's ADPCM, as the chip decodes it. */
typedef struct { int32_t signal, quant; } adpcm_t;
static uint8_t adpcm_encode(adpcm_t *state, int32_t sample) {
    static const int32_t table[8] = {230, 230, 230, 230, 307, 409, 512, 614};
    int32_t diff = sample - state->signal;
    uint8_t code = diff < 0 ? 8 : 0;
    int32_t magnitude = abs(diff) * 4 / state->quant;
    code |= (uint8_t)(magnitude > 7 ? 7 : magnitude);
    int32_t x = state->quant * ((code & 7) * 2 + 1) / 8;
    if (x > 0x7fff) x = 0x7fff;
    x = state->signal + (code & 8 ? -x : x);
    state->signal = x < -32768 ? -32768 : x > 32767 ? 32767 : x;
    int32_t quant = (state->quant * table[code & 7]) >> 8;
    state->quant = quant < 0x7f ? 0x7f : quant > 0x6000 ? 0x6000 : quant;
    return code;
}

static uint64_t g_phase;
/* Writes what the stream takes of one video frame's worth, in the game's
 * manner: whatever fits, in odd amounts. */
static void feed_pcm(afx_stream_t *stream, uint32_t want) {
    int16_t left[VIDEO_FRAME * 8], right[VIDEO_FRAME * 8];
    uint32_t space = afx_stream_space(stream);
    if (want > space) want = space;
    assert(want <= VIDEO_FRAME * 8);
    for (uint32_t i = 0; i < want; ++i) {
        left[i] = (int16_t)lrint(8000.0 * sin(2.0 * M_PI * (double)((g_phase + i) % 100) / 100.0));
        right[i] = (int16_t)lrint(8000.0 * sin(2.0 * M_PI * (double)((g_phase + i) % 50) / 50.0));
    }
    const void *const data[2] = { left, right };
    assert(afx_stream_write(stream, data, want) == (int)want);
    g_phase += want;
}

static void test_pcm16(void) {
    afx_stream_config_t config = { .channels = 2, .rate_hz = RATE, .format = AFX_STREAM_PCM16,
                                   .ring_frames = 4096 };
    afx_stream_t *stream;
    afx_mem_stats_t before, after;
    assert(afx_mem_stats(&before) == AFX_OK);
    assert(afx_stream_open(&config, &stream) == AFX_OK);
    assert(afx_stream_space(stream) == 4096);
    g_phase = 0;
    out_frames = 0;
    feed_pcm(stream, 3000);
    assert(afx_stream_queued(stream) == 3000);
    assert(afx_stream_start(stream) == AFX_OK);
    /* Two seconds: the ring wraps some twenty times. */
    for (int frame = 0; frame < 120; ++frame) {
        render(VIDEO_FRAME);
        feed_pcm(stream, VIDEO_FRAME * 2);
    }
    double level, change;
    measure(0, RATE / 2, out_frames, 100, &level, &change);
    printf("pcm16 left: level %.0f, change over a period %.1f\n", level, change);
    assert(level > 3000 && change < level / 200);
    measure(1, RATE / 2, out_frames, 50, &level, &change);
    printf("pcm16 right: level %.0f, change over a period %.1f\n", level, change);
    assert(level > 3000 && change < level / 200);
    /* Hard pans: the left side holds none of the right channel's octave. */
    measure(0, RATE / 2, out_frames, 50, &level, &change);
    assert(change > level);
    assert(afx_stream_underruns(stream) == 0);
    uint64_t played = afx_stream_played(stream);
    printf("pcm16: %u rendered, %u played by the clock, %u queued\n", out_frames,
           (unsigned)played, afx_stream_queued(stream));
    assert(played + 200 > out_frames && played < out_frames + 200);

    /* A bank loads while the stream plays; both use the sound DMA channel. */
    afx_bank_t bank = {0};
    assert(afx_bank_load_memory(&bank, bank_file, sizeof(bank_file)) == AFX_OK);
    assert(afx_bank_release(&bank) == AFX_OK);

    /* Starve it, then feed it again: it recovers. */
    render(RATE / 4);
    assert(afx_stream_poll(stream) >= 0);
    assert(afx_stream_underruns(stream) == 1);
    for (int frame = 0; frame < 40; ++frame) {
        feed_pcm(stream, VIDEO_FRAME * 2);
        render(VIDEO_FRAME);
    }
    assert(afx_stream_underruns(stream) == 1);
    measure(0, out_frames - RATE / 4, out_frames, 100, &level, &change);
    printf("pcm16 after an underrun: level %.0f, change %.1f\n", level, change);
    assert(level > 3000 && change < level / 200);

    /* Stopped, it is silent; started again, it plays from the ring's beginning. */
    assert(afx_stream_stop(stream) == AFX_OK);
    assert(afx_stream_played(stream) == 0 && afx_stream_queued(stream) == 0);
    render(RATE / 10);
    measure(0, out_frames - 2000, out_frames, 100, &level, &change);
    assert(level < 1);
    g_phase = 0;
    feed_pcm(stream, 2000);
    assert(afx_stream_gain(stream, 128) == AFX_OK);
    assert(afx_stream_start(stream) == AFX_OK);
    for (int frame = 0; frame < 20; ++frame) {
        render(VIDEO_FRAME);
        feed_pcm(stream, VIDEO_FRAME * 2);
    }
    measure(0, out_frames - RATE / 5, out_frames, 100, &level, &change);
    printf("pcm16 restarted at half gain: level %.0f, change %.1f\n", level, change);
    assert(level > 1500 && level < 4500 && change < level / 200);
    assert(afx_stream_pan(stream, 0, 16) == AFX_OK);

    assert(afx_stream_close(stream) == AFX_OK);
    assert(afx_stream_write(stream, NULL, 0) == -AFX_INVALID_HANDLE);
    render(RATE / 10);
    assert(afx_mem_stats(&after) == AFX_OK);
    assert(!memcmp(&before, &after, sizeof(before)));
}

static void test_adpcm(void) {
    afx_stream_config_t config = { .channels = 1, .rate_hz = 22050, .format = AFX_STREAM_ADPCM,
                                   .ring_frames = 4096 };
    afx_stream_t *stream;
    adpcm_t encoder = { 0, 0x7f };
    uint64_t phase = 0;
    assert(afx_stream_open(&config, &stream) == AFX_OK);
    out_frames = 0;
    for (int frame = 0; frame < 150; ++frame) {
        uint8_t bytes[1024];
        uint32_t want = afx_stream_space(stream) & ~1u;
        if (want > 2 * sizeof(bytes)) want = 2 * sizeof(bytes);
        for (uint32_t i = 0; i < want; ++i) {
            int32_t sample = (int32_t)lrint(8000.0 * sin(2.0 * M_PI * (double)((phase + i) % 50) / 50.0));
            uint8_t code = adpcm_encode(&encoder, sample);
            if (i & 1) bytes[i / 2] |= (uint8_t)(code << 4); else bytes[i / 2] = code;
        }
        const void *const data[1] = { bytes };
        assert(afx_stream_write(stream, data, want) == (int)want);
        phase += want;
        if (frame == 2) assert(afx_stream_start(stream) == AFX_OK);
        if (frame >= 2) render(VIDEO_FRAME);
    }
    double level, change;
    /* 50 frames at 22050 Hz are 100 output samples. */
    measure(0, RATE / 2, out_frames, 100, &level, &change);
    printf("adpcm: level %.0f, change over a period %.1f, %u underruns\n", level, change,
           afx_stream_underruns(stream));
    assert(level > 3500 && level < 6500 && change < level / 20);
    assert(afx_stream_underruns(stream) == 0);
    uint64_t played = afx_stream_played(stream);
    assert(played * 2 + 400 > out_frames && played * 2 < out_frames + 400);
    assert(afx_stream_flush(stream) == AFX_OK);
    assert(afx_stream_close(stream) == AFX_OK);
}

void afx_host_dma_hold(bool hold);
void afx_host_dma_finish(void);

/* Writes what the stream takes of want frames of a tone of a 100-frame
 * period, to each of its channels. */
static void feed_tone(afx_stream_t *stream, uint32_t want, double amplitude, uint64_t *phase) {
    int16_t samples[2048];
    uint32_t space = afx_stream_space(stream);
    if (want > space) want = space;
    assert(want <= 2048);
    for (uint32_t i = 0; i < want; ++i)
        samples[i] = (int16_t)lrint(amplitude * sin(2.0 * M_PI * (double)((*phase + i) % 100) / 100.0));
    const void *const data[2] = { samples, samples };
    assert(afx_stream_write(stream, data, want) == (int)want);
    *phase += want;
}

/* Two streams share the sound DMA channel, music and a voice over it. On a
 * console a transfer takes a while: here one stays in flight until the
 * frame's calls are done, so the voice's calls, which come after the
 * music's, find the channel taken every frame. Its data must move when the
 * music's transfer ends. */
static void test_shared_channel(void) {
    afx_stream_config_t music_config = { .channels = 2, .rate_hz = RATE, .format = AFX_STREAM_PCM16,
                                         .ring_frames = 4096 };
    afx_stream_config_t voice_config = { .channels = 1, .rate_hz = RATE / 2,
                                         .format = AFX_STREAM_PCM16, .ring_frames = 4096 };
    afx_stream_t *music, *voice;
    uint64_t music_phase = 0, voice_phase = 0;
    assert(afx_stream_open(&music_config, &music) == AFX_OK);
    assert(afx_stream_open(&voice_config, &voice) == AFX_OK);
    out_frames = 0;
    feed_tone(music, 2000, 0, &music_phase);
    feed_tone(voice, 1000, 8000, &voice_phase);
    assert(afx_stream_start(music) == AFX_OK);
    assert(afx_stream_start(voice) == AFX_OK);
    afx_host_dma_hold(true);
    for (int frame = 0; frame < 60; ++frame) {
        feed_tone(music, VIDEO_FRAME * 2, 0, &music_phase);
        feed_tone(voice, VIDEO_FRAME, 8000, &voice_phase);
        assert(afx_stream_poll(music) >= 0);
        assert(afx_stream_poll(voice) >= 0);
        afx_host_dma_finish();
        render(VIDEO_FRAME);
    }
    afx_host_dma_hold(false);
    double level, change;
    /* 100 frames at 22050 Hz are 200 output samples. */
    measure(0, RATE / 2, out_frames, 200, &level, &change);
    printf("shared channel: voice level %.0f, change over a period %.1f, %u underruns, music %u\n",
           level, change, afx_stream_underruns(voice), afx_stream_underruns(music));
    assert(level > 3500 && level < 6500 && change < level / 200);
    assert(afx_stream_underruns(voice) == 0 && afx_stream_underruns(music) == 0);
    assert(afx_stream_close(voice) == AFX_OK);
    assert(afx_stream_close(music) == AFX_OK);
}

int main(void) {
    assert(afx_init(firmware, sizeof(firmware)) == AFX_OK);
    afx_stream_config_t bad = { .channels = 2, .rate_hz = RATE, .ring_frames = 4100 };
    afx_stream_t *stream;
    assert(afx_stream_open(&bad, &stream) == -AFX_BAD_BOUNDS && !stream);
    test_pcm16();
    test_adpcm();
    test_shared_channel();
    afx_shutdown();
    puts("stream checks passed");
    return 0;
}
