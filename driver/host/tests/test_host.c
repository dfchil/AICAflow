/* Host backend: the real firmware and SH4 library on the software AICA. */
#include "kos.h"
#include "aica.h"

#include <aicaflow/bank.h>
#include <aicaflow/host.h>
#include <aicaflow/host_audio.h>

#include <assert.h>
#include <math.h>
#include <stdalign.h>
#include <stdlib.h>
#include <string.h>

alignas(32) static const unsigned char firmware[] = {
#embed "../../../firmware/aicaflow.drv"
};
alignas(32) static const unsigned char flow_file[] = {
#embed "../../build/long.afx"
};
alignas(32) static const unsigned char bank_file[] = {
#embed "../../build/long.afb"
};

static volatile int ended;
static void on_end(afx_instance_t instance, const afx_instance_status_t *status, void *user) {
    (void)instance; (void)status; (void)user;
    ended = 1;
}

int main(void) {
    assert(afx_init(firmware, sizeof(firmware)) == AFX_OK);
    afx_bank_t bank = {0};
    afx_asset_t flow;
    afx_instance_t instance;
    assert(afx_bank_load_memory(&bank, bank_file, sizeof(bank_file)) == AFX_OK);
    assert(afx_bank_flow_upload(&bank, flow_file, sizeof(flow_file), &flow) == AFX_OK);
    afx_set_end_callback(on_end, NULL);
    assert(afx_instance_activate(flow, &instance) == AFX_OK);
    static int16_t audio[2 * 44100];
    afx_host_audio_render(audio, 44100);
    double energy = 0;
    int peak = 0;
    for (unsigned i = 0; i < 2 * 44100; ++i) {
        energy += (double)audio[i] * audio[i];
        if (abs(audio[i]) > peak) peak = abs(audio[i]);
    }
    double rms = sqrt(energy / (2 * 44100));
    printf("one second of the long fixture: rms %.0f peak %d\n", rms, peak);
    assert(rms > 100 && peak < 32767);
    /* A gain ramp: said once, and the firmware steps it on its own clock. To
     * silence over 400 ticks (about 0.4 s), then back over 200. */
    assert(afx_instance_gain_ramp(instance, 0, 400) == AFX_OK);
    double down[6], up[4];
    for (unsigned block = 0; block < 6; ++block) {
        afx_host_audio_render(audio, 4410);
        energy = 0;
        for (unsigned i = 0; i < 2 * 4410; ++i) energy += (double)audio[i] * audio[i];
        down[block] = sqrt(energy / (2 * 4410));
    }
    printf("ramp to silence over 400 ticks, rms per 100 ms: %.0f %.0f %.0f %.0f %.0f %.0f\n",
           down[0], down[1], down[2], down[3], down[4], down[5]);
    assert(down[0] > down[1] && down[1] > down[2] && down[2] > down[3] && down[5] < 2);
    assert(afx_instance_gain_ramp(instance, 255, 200) == AFX_OK);
    for (unsigned block = 0; block < 4; ++block) {
        afx_host_audio_render(audio, 4410);
        energy = 0;
        for (unsigned i = 0; i < 2 * 4410; ++i) energy += (double)audio[i] * audio[i];
        up[block] = sqrt(energy / (2 * 4410));
    }
    printf("and back over 200 ticks: %.0f %.0f %.0f %.0f\n", up[0], up[1], up[2], up[3]);
    assert(up[0] < up[1] && up[1] < up[2] && up[3] > rms / 3);
    assert(afx_instance_stop(instance) == AFX_OK);
    for (int waited = 0; !ended && waited < 200; ++waited) afx_test_sleep(10);
    assert(ended);
    int freed = afx_asset_free(flow);
    printf("free after the end callback: %d\n", freed);
    assert(freed == AFX_OK);
    assert(afx_bank_release(&bank) == AFX_OK);
    afx_shutdown();
    puts("host backend checks passed");
    return 0;
}
