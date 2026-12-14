/* Hardware check of the restart report of firmware ABI 17 (make -C driver
 * restart-check), with the long quickstart fixture of tests/make_fixtures.py:
 * the ARM7 is reset under the running driver, first through the AICA's reset
 * bit alone and then with KOS's spu_disable() and spu_enable(). Each time
 * afx_restarted() turns true, the command calls refuse, and afx_shutdown()
 * with afx_init() plays again. Listen as well: the tone stops at each reset
 * and comes back after each start. */
#include <kos.h>
#include <aicaflow/bank.h>
#include <aicaflow/host.h>
#include <aicaflow/protocol.h>
#include <stddef.h>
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

#define AICA_RESET 0xa0702c00u
#define AICA_RAM   0xa0800000u

static int failures;
static void check(const char *name, int ok) {
    printf("AFX_RESTART %s %s\n", ok ? "ok  " : "FAIL", name);
    if (!ok) ++failures;
}
static uint32_t queue_word(size_t offset) {
    return g2_read_32(AICA_RAM + AFX_QUEUE_ADDR + offset);
}
static int running(afx_instance_t instance) {
    uint64_t start = timer_ms_gettime64();
    afx_instance_status_t status = {0};
    while (timer_ms_gettime64() - start < 1000 && !afx_instance_status(instance, &status) &&
           status.state != AFX_RUNNING) thd_sleep(1);
    return status.state == AFX_RUNNING;
}
/* The driver started, the fixture loaded and its flow running. */
static int start(afx_instance_t *instance, afx_asset_t *flow) {
    int result = afx_init(firmware, sizeof(firmware));
    if (result) return result;
    afx_bank_t bank = {0};
    if ((result = afx_bank_load_memory(&bank, bank_file, sizeof(bank_file)))) return result;
    if ((result = afx_bank_flow_upload(&bank, flow_file, sizeof(flow_file), flow))) return result;
    if ((result = afx_instance_activate(*flow, instance))) return result;
    return running(*instance) ? 0 : -AFX_TIMEOUT;
}
static void reset_bit(void) {
    uint32_t value = g2_read_32(AICA_RESET);
    g2_write_32(AICA_RESET, value | 1u);
    thd_sleep(2);
    g2_write_32(AICA_RESET, value & ~1u);
}
static void reset_kos(void) {
    spu_disable();
    thd_sleep(2);
    spu_enable();
}
/* One reset under the running driver, and what the host makes of it. */
static void round_of(const char *name, void (*reset)(void), afx_instance_t instance, afx_asset_t flow) {
    printf("AFX_RESTART %s: boots=%lu overflows=%lu before\n", name,
           (unsigned long)queue_word(offsetof(afx_cmd_queue_t, boots)),
           (unsigned long)queue_word(offsetof(afx_cmd_queue_t, event_overflows)));
    check("not restarted while it plays", !afx_restarted());
    uint64_t at = timer_ms_gettime64();
    reset();
    while (!afx_restarted() && timer_ms_gettime64() - at < 2000) thd_sleep(1);
    printf("AFX_RESTART %s: restarted=%d after %lu ms, boots=%lu overflows=%lu\n", name,
           afx_restarted(), (unsigned long)(timer_ms_gettime64() - at),
           (unsigned long)queue_word(offsetof(afx_cmd_queue_t, boots)),
           (unsigned long)queue_word(offsetof(afx_cmd_queue_t, event_overflows)));
    check("restart seen", afx_restarted());
    afx_instance_t other;
    int stopped = afx_instance_stop(instance), activated = afx_instance_activate(flow, &other);
    printf("AFX_RESTART %s: stop=%d activate=%d\n", name, stopped, activated);
    check("commands refused", stopped == -AFX_UNSUPPORTED && activated == -AFX_UNSUPPORTED);
    thd_sleep(3000); /* Silence to hear. */
    check("still restarted", afx_restarted());
    afx_shutdown();
}

int main(void) {
    afx_instance_t instance;
    afx_asset_t flow;
    int result = start(&instance, &flow);
    printf("AFX_RESTART start=%d\n", result);
    if (result) { afx_shutdown(); return 1; }
    thd_sleep(3000);

    round_of("reset bit", reset_bit, instance, flow);
    result = start(&instance, &flow);
    printf("AFX_RESTART start=%d\n", result);
    check("plays again after the reset bit", !result && !afx_restarted());
    if (result) { afx_shutdown(); return 1; }
    thd_sleep(3000);

    round_of("spu_disable", reset_kos, instance, flow);
    result = start(&instance, &flow);
    printf("AFX_RESTART start=%d\n", result);
    check("plays again after spu_disable", !result && !afx_restarted());
    if (!result) {
        thd_sleep(3000);
        check("not restarted at the end", !afx_restarted());
        check("stop", !afx_instance_stop(instance));
        thd_sleep(100);
    }
    afx_shutdown();
    printf("AFX_RESTART %s (%d failures)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
