/* afx_stream_write_lent (sh4/src/stream.c): the same writes through it and
 * through afx_stream_write leave the same rings, on the simulated transport
 * whose DMA ends only in thd_pass(). The caller's data is overwritten as
 * soon as afx_stream_lending() allows, so a transfer that read it later
 * would leave other rings. Writes of whole and part blocks, aligned and not,
 * with transfers ending between them or not. */
#include <aicaflow/stream.h>

#include <stdalign.h>

#include "test_transport.c"

enum { RING_FRAMES = 4096, CHANNELS = 2 };

alignas(32) static int16_t source[CHANNELS][RING_FRAMES + 64];
static uint8_t rings[2][AFX_AICA_RAM_SIZE];
static unsigned lent_transfers;

static void firmware(uint8_t image[64]) {
    uint32_t manifest[] = {AFX_FIRMWARE_MAGIC, AFX_ABI_VERSION, AFX_LAYOUT_ID, 64, 64,
                           AFX_ASSET_MAX, AFX_PRIVATE_BASE + 64 * sizeof(afx_runtime_slot_t),
                           AFX_STACK_BASE};
    memset(image, 0, 64);
    for (unsigned i = 0; i < 8; ++i) afx_write32(image + 32 + 4 * i, manifest[i]);
}

static void run(int lent, uint8_t *out) {
    uint8_t fw[64];
    uint32_t lcg = 777u, given = 0;
    firmware(fw);
    assert(afx_init(fw, sizeof(fw)) == AFX_OK);
    afx_stream_config_t config = {.format = AFX_STREAM_PCM16, .channels = CHANNELS,
                                  .rate_hz = 44100, .ring_frames = RING_FRAMES};
    afx_stream_t *stream;
    assert(afx_stream_open(&config, &stream) == AFX_OK);
    for (unsigned c = 0; c < CHANNELS; ++c)
        for (unsigned i = 0; i < RING_FRAMES + 64; ++i) source[c][i] = (int16_t)(i * 7u + c * 1000u + 1u);
    for (unsigned step = 0; step < 400 && given < RING_FRAMES - 64; ++step) {
        lcg = lcg * 1664525u + 1013904223u;
        /* mostly whole blocks, as a renderer writes; after part of one, the
         * rest of it, so the stage can empty and lending resume */
        uint32_t frames = (lcg >> 20) & 3u ? ((lcg >> 8) % 6u + 1u) * 16u : (lcg >> 8) % 50u + 1u;
        if (given & 15u) frames = 16u - (given & 15u) + ((lcg >> 8) & 1u) * 16u;
        if (frames > RING_FRAMES - 32u - given) frames = RING_FRAMES - 32u - given;
        /* half the time all earlier writes have reached the ring, as a frame later */
        if ((lcg >> 24) & 1u)
            for (unsigned k = 0; k < 4; ++k) {
                (void)afx_stream_poll(stream);
                while (dma_source) thd_pass();
            }
        const void *data[CHANNELS] = {&source[0][given], &source[1][given]};
        const uint8_t *before = (const uint8_t *)data[0];
        unsigned transfers = dma_transfers;
        int taken = lent ? afx_stream_write_lent(stream, data, frames)
                         : afx_stream_write(stream, data, frames);
        assert(taken == (int)frames);
        /* a lent batch's first transfer reads channel 0 where it was given */
        if (lent && dma_transfers != transfers && dma_source == before) ++lent_transfers;
        given += frames;
        /* what the stream no longer reads, the caller may change */
        if (!afx_stream_lending(stream))
            for (unsigned c = 0; c < CHANNELS; ++c) memset(source[c], 0x5a, given * 2u);
    }
    assert(afx_stream_flush(stream) == AFX_OK);
    while (afx_stream_poll(stream)) thd_pass();
    assert(!afx_stream_lending(stream));
    assert(afx_stream_queued(stream) == ((given + 15u) & ~15u));
    memcpy(out, ram, AFX_AICA_RAM_SIZE);
    afx_shutdown();
}

int main(void) {
    run(0, rings[0]);
    run(1, rings[1]);
    assert(lent_transfers > 20);
    assert(!memcmp(rings[0], rings[1], AFX_AICA_RAM_SIZE));
    printf("stream lent: %u batches from the caller's data\n", lent_transfers);
    puts("stream lent: PASS");
    return 0;
}
