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

void afx_host_spu_enable(void);

/* The sound processor starts the firmware again under the program, its memory
 * as it was: the library sees it at the boot report, sends it nothing more,
 * and a new afx_init() plays again. */
static void test_restart(void) {
    assert(afx_init(firmware, sizeof(firmware)) == AFX_OK && !afx_restarted());
    afx_bank_t bank = {0};
    afx_asset_t flow;
    afx_instance_t instance, other;
    assert(afx_bank_load_memory(&bank, bank_file, sizeof(bank_file)) == AFX_OK);
    assert(afx_bank_flow_upload(&bank, flow_file, sizeof(flow_file), &flow) == AFX_OK);
    assert(afx_instance_activate(flow, &instance) == AFX_OK);
    /* Every report of the activation is in before the restart, so what the
     * library sees after it is the new start's own report. */
    afx_test_sleep(100);
    assert(!afx_restarted());
    afx_host_spu_enable();
    for (int waited = 0; !afx_restarted() && waited < 200; ++waited) afx_test_sleep(10);
    assert(afx_restarted());
    assert(afx_instance_stop(instance) == -AFX_UNSUPPORTED);
    assert(afx_instance_activate(flow, &other) == -AFX_UNSUPPORTED);
    afx_shutdown();
    assert(afx_init(firmware, sizeof(firmware)) == AFX_OK && !afx_restarted());
    bank = (afx_bank_t){0};
    assert(afx_bank_load_memory(&bank, bank_file, sizeof(bank_file)) == AFX_OK);
    assert(afx_bank_flow_upload(&bank, flow_file, sizeof(flow_file), &flow) == AFX_OK);
    assert(afx_instance_activate(flow, &instance) == AFX_OK);
    static int16_t audio[2 * 4410];
    afx_host_audio_render(audio, 4410);
    int peak = 0;
    for (unsigned i = 0; i < 2 * 4410; ++i)
        if (abs(audio[i]) > peak) peak = abs(audio[i]);
    assert(peak > 0 && !afx_restarted());
    afx_shutdown();
    puts("restart seen, and the driver started again");
}

int main(void) {
    test_restart();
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
