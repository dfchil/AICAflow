/* afx_stream_write_lent (sh4/src/stream.c): the same writes through it and
 * through afx_stream_write leave the same rings, on the simulated transport
 * whose DMA ends only in thd_pass() and refuses a start while a transfer
 * runs. Two streams, stereo and mono, are written one after the other, so
 * the second often finds the channel busy: its lent batch then waits and
 * starts when the transfer on the channel ends. The caller's data is
 * overwritten as soon as afx_stream_lending() allows, so a transfer that
 * read it later would leave other rings. Writes of whole and part blocks,
 * aligned and not, with transfers ending between them or not. */
#include <aicaflow/stream.h>

#include <stdalign.h>

#include "test_transport.c"

enum { RING_FRAMES = 4096, STREAMS = 2 };

alignas(32) static int16_t source[STREAMS][2][RING_FRAMES + 64];
static uint8_t rings[2][AFX_AICA_RAM_SIZE];
static unsigned lent_batches[STREAMS], waited_batches[STREAMS];

static void firmware(uint8_t image[64]) {
    uint32_t manifest[] = {AFX_FIRMWARE_MAGIC, AFX_ABI_VERSION, AFX_LAYOUT_ID, 64, 64,
                           AFX_ASSET_MAX, AFX_PRIVATE_BASE + 64 * sizeof(afx_runtime_slot_t),
                           AFX_STACK_BASE};
    memset(image, 0, 64);
    for (unsigned i = 0; i < 8; ++i) afx_write32(image + 32 + 4 * i, manifest[i]);
}

/* the transfer on the channel ends, and with it whatever its end starts */
static void drain(afx_stream_t *const streams[]) {
    for (unsigned k = 0; k < 4; ++k) {
        for (unsigned s = 0; s < STREAMS; ++s) (void)afx_stream_poll(streams[s]);
        while (dma_source) thd_pass();
    }
}

static void run(int lent, uint8_t *out) {
    static const unsigned channels[STREAMS] = {2, 1};
    uint8_t fw[64];
    uint32_t lcg = 777u, given[STREAMS] = {0};
    afx_stream_t *streams[STREAMS];
    firmware(fw);
    assert(afx_init(fw, sizeof(fw)) == AFX_OK);
    dma_refuse_busy = 1;
    for (unsigned s = 0; s < STREAMS; ++s) {
        afx_stream_config_t config = {.format = AFX_STREAM_PCM16, .channels = channels[s],
                                      .rate_hz = 44100, .ring_frames = RING_FRAMES};
        assert(afx_stream_open(&config, &streams[s]) == AFX_OK);
        for (unsigned c = 0; c < channels[s]; ++c)
            for (unsigned i = 0; i < RING_FRAMES + 64; ++i)
                source[s][c][i] = (int16_t)(i * 7u + c * 1000u + s * 3000u + 1u);
    }
    for (unsigned step = 0; step < 800; ++step) {
        unsigned s = step % STREAMS;
        lcg = lcg * 1664525u + 1013904223u;
        /* half the time, before the first stream's write, all earlier
         * writes have reached the rings, as a frame later */
        if (!s && (lcg >> 24) & 1u) drain(streams);
        if (given[s] >= RING_FRAMES - 64) continue;
        /* mostly whole blocks, as a renderer writes; after part of one, the
         * rest of it, so the stage can empty and lending resume */
        uint32_t frames = (lcg >> 20) & 3u ? ((lcg >> 8) % 6u + 1u) * 16u : (lcg >> 8) % 50u + 1u;
        if (given[s] & 15u) frames = 16u - (given[s] & 15u) + ((lcg >> 8) & 1u) * 16u;
        if (frames > RING_FRAMES - 32u - given[s]) frames = RING_FRAMES - 32u - given[s];
        const void *data[2] = {&source[s][0][given[s]], &source[s][1][given[s]]};
        unsigned transfers = dma_transfers;
        const void *busy = dma_source;
        int taken = lent ? afx_stream_write_lent(streams[s], data, frames)
                         : afx_stream_write(streams[s], data, frames);
        assert(taken == (int)frames);
        if (lent && afx_stream_lending(streams[s]) && (frames & ~15u)) {
            /* a lent batch: started from the data as given, or waiting */
            if (dma_transfers != transfers && dma_source == data[0]) ++lent_batches[s];
            else if (busy) ++waited_batches[s];
        }
        given[s] += frames;
        /* what the stream no longer reads, the caller may change */
        if (!afx_stream_lending(streams[s]))
            for (unsigned c = 0; c < channels[s]; ++c) memset(source[s][c], 0x5a, given[s] * 2u);
    }
    for (unsigned s = 0; s < STREAMS; ++s) assert(afx_stream_flush(streams[s]) == AFX_OK);
    for (unsigned k = 0; k < 8; ++k) drain(streams);
    for (unsigned s = 0; s < STREAMS; ++s) {
        assert(!afx_stream_lending(streams[s]) && !afx_stream_poll(streams[s]));
        assert(afx_stream_queued(streams[s]) == ((given[s] + 15u) & ~15u));
    }
    memcpy(out, ram, AFX_AICA_RAM_SIZE);
    dma_refuse_busy = 0;
    afx_shutdown();
}

int main(void) {
    run(0, rings[0]);
    run(1, rings[1]);
    assert(!memcmp(rings[0], rings[1], AFX_AICA_RAM_SIZE));
    printf("stream lent: batches from the caller's data %u and %u, waiting for the channel %u and %u\n",
           lent_batches[0], lent_batches[1], waited_batches[0], waited_batches[1]);
    assert(lent_batches[0] > 20 && waited_batches[1] > 10);
    puts("stream lent: PASS");
    return 0;
}
