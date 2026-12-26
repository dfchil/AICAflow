/* Run with `make -C driver api-bench` in the KOS environment, then
 * kos-tool -f -t "$DCTOOL_HOST" -x driver/build/bench_api.elf.
 * Times the SH-4's side of the public calls a game makes per sound, with the
 * long quickstart fixture of tests/make_fixtures.py: afx_instance_activate,
 * afx_instance_patch of one field, afx_instance_gain and afx_instance_stop,
 * each call alone. The firmware runs: between instances the SH-4 sleeps, so
 * the ring never fills and no call waits for room. The same source builds
 * against any ABI with this public API, so two trees compare call for call. */
#include <kos.h>
#include <aicaflow/bank.h>
#include <aicaflow/host.h>
#include <stdio.h>
#include <stdalign.h>

alignas(32) static const unsigned char firmware[] = {
#embed "../../firmware/aicaflow.drv"
};
alignas(32) static const unsigned char flow_file[] = {
#embed "../build/long.afx"
};
alignas(32) static const unsigned char bank_file[] = {
#embed "../build/long.afb"
};

#define ROUNDS 8u
#define INSTANCES 8u
enum { ACTIVATE, PATCH, GAIN, STOP, CALLS };
static const char *const names[CALLS] = {"activate", "patch", "gain", "stop"};

static volatile unsigned ended;
static void on_end(afx_instance_t instance, const afx_instance_status_t *status, void *user) {
    (void)instance; (void)status; (void)user;
    ++ended;
}

int main(int, char **) {
    int result = afx_init(firmware, sizeof(firmware));
    afx_bank_t bank = {0};
    afx_asset_t flow = 0;
    if (!result) result = afx_bank_load_memory(&bank, bank_file, sizeof(bank_file));
    if (!result) result = afx_bank_flow_upload(&bank, flow_file, sizeof(flow_file), &flow);
    if (result) {
        printf("API_BENCH FAIL setup=%d\n", result);
        return 1;
    }
    afx_set_end_callback(on_end, NULL);
    printf("API_BENCH BEGIN abi=%u rounds=%u instances=%u\n", (unsigned)AFX_ABI_VERSION, ROUNDS, INSTANCES);
    uint64_t total[CALLS] = {0}, worst[CALLS] = {0};
    unsigned calls[CALLS] = {0}, failures = 0, expected = 0;
    const uint16_t direct = 0x0f00u;
    for (unsigned round = 0; round < ROUNDS; ++round) {
        afx_instance_t instances[INSTANCES];
        unsigned live = 0;
        for (unsigned i = 0; i < INSTANCES; ++i) {
            int results[CALLS - 1];
            uint64_t spent[CALLS - 1];
            for (unsigned call = 0; call < CALLS - 1; ++call) {
                uint64_t begin = timer_ns_gettime64();
                if (call == ACTIVATE) results[call] = afx_instance_activate(flow, &instances[live]);
                else if (call == PATCH)
                    results[call] = afx_instance_patch(instances[live], 0, 1u << AFX_FIELD_DIRECT, &direct);
                else results[call] = afx_instance_gain(instances[live], 200);
                spent[call] = timer_ns_gettime64() - begin;
                if (results[call]) break;
            }
            if (results[ACTIVATE]) {
                printf("API_BENCH round=%u instance=%u activate=%d\n", round, i, results[ACTIVATE]);
                ++failures;
                break;
            }
            ++live;
            for (unsigned call = 0; call < CALLS - 1; ++call) {
                if (results[call]) {
                    printf("API_BENCH round=%u instance=%u %s=%d\n", round, i, names[call], results[call]);
                    ++failures;
                    break;
                }
                total[call] += spent[call];
                if (spent[call] > worst[call]) worst[call] = spent[call];
                ++calls[call];
            }
            thd_sleep(2);
        }
        for (unsigned i = 0; i < live; ++i) {
            uint64_t begin = timer_ns_gettime64();
            int stopped = afx_instance_stop(instances[i]);
            uint64_t spent = timer_ns_gettime64() - begin;
            if (stopped) {
                printf("API_BENCH round=%u instance=%u stop=%d\n", round, i, stopped);
                ++failures;
                continue;
            }
            ++expected;
            total[STOP] += spent;
            if (spent > worst[STOP]) worst[STOP] = spent;
            ++calls[STOP];
            thd_sleep(2);
        }
        uint64_t start = timer_ms_gettime64();
        while (ended < expected && timer_ms_gettime64() - start < 2000) thd_sleep(1);
        if (ended < expected) {
            printf("API_BENCH round=%u ended=%u expected=%u\n", round, ended, expected);
            ++failures;
        }
    }
    for (unsigned call = 0; call < CALLS; ++call)
        printf("API_BENCH MEAN call=%s calls=%u ns=%llu worst_ns=%llu\n", names[call], calls[call],
               calls[call] ? (unsigned long long)(total[call] / calls[call]) : 0ull,
               (unsigned long long)worst[call]);
    (void)afx_asset_release(flow);
    (void)afx_asset_release(bank.asset);
    afx_shutdown();
    printf("API_BENCH DONE failures=%u\n", failures);
    return failures ? 1 : 0;
}
