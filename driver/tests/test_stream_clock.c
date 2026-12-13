/* A stream's clock between its readings over G2 (sh4/src/stream.c,
 * clock_ticks): the real stream code on the simulated transport, with the
 * firmware's tick and the host's millisecond timer both worked out here from
 * one time in microseconds. A tick is 44 samples at 44100 Hz. */
#include <aicaflow/stream.h>

#include "test_transport.c"

enum { RATE = 44100, TICK_SAMPLES = 44, RING_FRAMES = 4096, CHUNK = 16 };

#ifndef SEED
#define SEED 12345u
#endif
static uint64_t now_us;
static uint32_t lcg = SEED;
/* The host's timer counts this many thousandths of the real milliseconds. */
static uint32_t timer_permille = 1000;

static uint32_t random_below(uint32_t limit) {
    lcg = lcg * 1664525u + 1013904223u;
    return (lcg >> 8) % limit;
}
static uint32_t tick_at(uint64_t us) {
    return (uint32_t)(us * RATE / (TICK_SAMPLES * UINT64_C(1000000)));
}
/* The time moves on; the firmware's snapshot of its clock is stale by old. */
static void advance(uint32_t us, uint32_t old) {
    now_us += us;
    clock_ms = now_us * timer_permille / 1000000u;
    afx_write32(ram + AFX_STATUS_ADDR + offsetof(afx_status_t, timer_ticks), tick_at(now_us - old));
}
static void firmware(uint8_t image[64]) {
    uint32_t manifest[] = {AFX_FIRMWARE_MAGIC, AFX_ABI_VERSION, AFX_LAYOUT_ID, 64, 64,
                           AFX_ASSET_MAX, AFX_PRIVATE_BASE + 64 * sizeof(afx_runtime_slot_t),
                           AFX_STACK_BASE};
    memset(image, 0, 64);
    for (unsigned i = 0; i < 8; ++i) afx_write32(image + 32 + 4 * i, manifest[i]);
}
static uint64_t written;
static void feed(afx_stream_t *stream, uint32_t frames) {
    static int16_t samples[RING_FRAMES];
    const void *channels[1] = {samples};
    uint32_t space = afx_stream_space(stream) & ~(uint32_t)(CHUNK - 1);
    if (frames > space) frames = space;
    assert(afx_stream_write(stream, channels, frames) == (int)frames);
    written += frames;
    while (dma_source) thd_pass();
    (void)afx_stream_poll(stream);
}
static afx_stream_t *open_stream(void) {
    afx_stream_config_t config = {.format = AFX_STREAM_PCM16, .channels = 1, .rate_hz = RATE,
                                  .ring_frames = RING_FRAMES};
    afx_stream_t *stream;
    assert(afx_stream_open(&config, &stream) == AFX_OK);
    written = 0;
    feed(stream, 2048);
    assert(written == 2048 && afx_stream_start(stream) == AFX_OK);
    return stream;
}

/* Ten seconds of calls at uneven times, fed as a program feeds it. Whatever
 * the host's timer, the stream is never ahead of the chip. Returns the
 * readings over G2 in the last nine seconds, and the calls then in *calls. */
static unsigned play(afx_stream_t *stream, unsigned *calls, uint32_t behind_ticks) {
    uint32_t start = afx_instance_start_tick(afx_stream_instance(stream));
    unsigned reads = clock_reads;
    uint64_t began = now_us, last_played = afx_stream_played(stream), most_behind = 0;
    *calls = 0;
    while (now_us - began < 10000000u) {
        if (now_us - began < 1000000u) { reads = clock_reads; *calls = 0; }
        advance(50u + random_below(2950u), random_below(900u));
        /* Samples the chip has played since the start tick, in whole ticks. */
        uint32_t tick = tick_at(now_us);
        uint64_t truth = (int32_t)(tick - start) > 0 ? (uint64_t)(tick - start) * TICK_SAMPLES : 0;
        uint64_t played = afx_stream_played(stream);
        uint32_t queued = afx_stream_queued(stream);
        *calls += 2;
        /* Never ahead of the chip, never back, and a few ticks behind at most. */
        assert(played <= truth && played >= last_played);
        if (truth - played > most_behind) most_behind = truth - played;
        assert(truth - played <= (uint64_t)behind_ticks * TICK_SAMPLES);
        last_played = played;
        /* What is counted as queued has not played. */
        assert(queued <= written && written - queued >= truth);
        if (queued < 1024) { feed(stream, 1024); *calls += 3; }
        assert(afx_stream_underruns(stream) == 0);
    }
    unsigned spent = clock_reads - reads;
    printf("stream clock: timer at %u.%u %%: %u calls in 9 s, %u readings over G2, "
           "played at most %u samples behind\n", (unsigned)(timer_permille / 10),
           (unsigned)(timer_permille % 10), *calls, spent, (unsigned)most_behind);
    return spent;
}

int main(void) {
    uint8_t fw[64];
    firmware(fw);
    assert(afx_init(fw, sizeof(fw)) == AFX_OK);
    clock_step = 0;
    advance(5000000u, 0);

    /* A timer that counts the console's milliseconds: once it has agreed
     * with the clock, one reading in 64 ms and the time to the next call. */
    afx_stream_t *stream = open_stream();
    assert(afx_instance_start_tick(afx_stream_instance(stream)) == tick_at(now_us) + 1u);
    unsigned calls, spent = play(stream, &calls, 7);
    assert(spent >= 9000u / 68u && spent <= 9000u / 64u + 1u && calls > 10000u);

    /* A reading that the millisecond changed under is not kept. */
    advance(100000u, 0);
    unsigned reads = clock_reads;
    clock_step = 1;
    (void)afx_stream_played(stream);
    clock_step = 0;
    advance(1000u, 0);
    (void)afx_stream_played(stream);
    assert(clock_reads - reads == 2);
    advance(1000u, 0);
    (void)afx_stream_played(stream);
    assert(clock_reads - reads == 2);

    /* A second stream goes by the timer from its first reading on. */
    uint64_t first_written = written;
    afx_stream_t *second = open_stream();
    reads = clock_reads;
    for (unsigned i = 0; i < 20; ++i) {
        advance(1000u, 0);
        (void)afx_stream_played(second);
    }
    assert(clock_reads - reads == 1);
    assert(afx_stream_close(second) == AFX_OK);
    written = first_written;

    /* Left unfed, it runs dry: an underrun, seen with the clock worked out. */
    advance(200000u, 0);
    assert(afx_stream_poll(stream) == 0 && afx_stream_underruns(stream) == 1);
    assert(afx_stream_close(stream) == AFX_OK);

    /* Whatever the timer, the stream is never ahead of the chip. One within
     * what crystals differ by is gone by all the time; one a percent off most
     * of the time, until the count since the anchor shows it; one far off, as
     * an overclocked console's, is found out by the first check, and the
     * stream reads the clock in every call, as it would without a timer. */
    enum { ALWAYS, MOSTLY, NEVER };
    static const struct { uint32_t permille; int trusted; } hosts[] = {
        {1002, ALWAYS}, {998, ALWAYS}, {1010, MOSTLY}, {990, MOSTLY},
        {1050, NEVER}, {950, NEVER}, {1200, NEVER}, {500, NEVER}};
    for (unsigned i = 0; i < sizeof(hosts) / sizeof(hosts[0]); ++i) {
        assert(afx_init(fw, sizeof(fw)) == AFX_OK);
        clock_step = 0;
        timer_permille = hosts[i].permille;
        advance(1000000u, 0);
        stream = open_stream();
        spent = play(stream, &calls, hosts[i].trusted == NEVER ? 3 : 9);
        if (hosts[i].trusted == ALWAYS) assert(spent <= 9000u / 60u);
        else if (hosts[i].trusted == MOSTLY) assert(spent <= calls * 2u / 5u);
        /* Every call that looks at the clock reads it. */
        else assert(spent >= calls * 9u / 10u);
        assert(afx_stream_close(stream) == AFX_OK);
    }

    afx_shutdown();
    puts("stream clock: PASS");
    return 0;
}
