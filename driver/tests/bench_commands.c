/* Run with `make -C driver commands-bench` in the KOS environment, then
 * kos-tool -f -t "$DCTOOL_HOST" -x driver/build/bench_commands.elf.
 * Times the SH-4's side of handing the firmware one command: the command's
 * words written to a ring slot in AICA RAM, then the head word, under one G2
 * lock each, as queue_command does. The ways: single writes of a 64-byte
 * command (ABI 14) and of a 32-byte one (ABI 15), and the store queues' bursts of
 * the same, locking the queues for each command or once for all; then a
 * copy of SA2's lock on Shinobi (engine/dc/aicaflow/aicaflow_shinobi.c),
 * which reads and suspends all four G2 DMA channels and waits on the FIFO
 * status twice, as syG2FifoWaitEmpty and syG2AicaFifoWaitEmpty do, and the
 * 32-byte writes with no lock at all, the floor. The store queues' ways
 * are skipped: on a console they lost words on the way to sound RAM. Last,
 * the 32-byte writes again with the ARM7 held in reset. Then commands of
 * fewer words, 2 to 6 and the head, written as queue_command writes them
 * (pio2 to pio6, and pio3sa2 under SA2's lock), and the waits on the FIFO
 * taken away: none after the lock's own for 2, 3, 7 and 8 words and the head
 * (pio2one to pio8one; eight and the head are one more than the FIFO holds),
 * and only the one before the head for 8 (pio8mid). The ways ending in gap
 * do other work between two commands, as a program does, so each command
 * finds the FIFO drained; "gap" is that work alone, to take off theirs. The
 * ring here is a scratch allocation: the firmware runs idle and reads none
 * of it. Every command is read back, a ring's worth at a time, once the
 * FIFO has drained and outside the time taken. */
#include <kos.h>
#include <aicaflow/host.h>
#include <dc/g2bus.h>
#include <dc/sq.h>
#include <dc/spu.h>
#include <stdio.h>

static const uint8_t firmware[] = {
#embed "../../firmware/aicaflow.drv"
};

#define SLOTS 32u
#define SLOT_BYTES 64u
#define COMMANDS 4096u
#define ROUNDS 6u

enum { LOCK, PIO64, PIO32, SQ64, SQ32, SQ64_HELD, SQ32_HELD, LOCK_SA2, PIO64_SA2, PIO32_SA2,
       PIO32_BARE, PIO2, PIO3, PIO4, PIO6, PIO3_SA2, PIO2_ONE, PIO3_ONE, PIO4_ONE, PIO6_ONE,
       PIO7_ONE, PIO8_ONE, PIO8_MID, GAP, PIO32_GAP, PIO2_GAP, PIO3_GAP, PIO3_ONE_GAP,
       PIO7_ONE_GAP, PIO8_ONE_GAP, WAYS };
static const char *const names[WAYS] = {"lock", "pio64", "pio32", "sq64", "sq32",
                                        "sq64held", "sq32held", "locksa2", "pio64sa2",
                                        "pio32sa2", "pio32bare", "pio2", "pio3", "pio4", "pio6",
                                        "pio3sa2", "pio2one", "pio3one", "pio4one", "pio6one",
                                        "pio7one", "pio8one", "pio8mid", "gap", "pio32gap",
                                        "pio2gap", "pio3gap", "pio3onegap", "pio7onegap",
                                        "pio8onegap"};
static const uint32_t words_of[WAYS] = {0, 16, 8, 16, 8, 16, 8, 0, 16, 8, 8,
                                        2, 3, 4, 6, 3, 2, 3, 4, 6, 7, 8, 8,
                                        0, 8, 2, 3, 3, 7, 8};

static uint32_t g_ring, g_head;

static volatile uint32_t *spu_word(uint32_t address) {
    return (volatile uint32_t *)(SPU_RAM_UNCACHED_BASE + address);
}
static void fill(uint32_t *words, uint32_t command, uint32_t way) {
    for (uint32_t i = 0; i < 16; ++i) words[i] = command * 0x9e3779b9u ^ (i << 24) ^ way;
}
/* SA2's lock and FIFO wait, on KOS's registers: each G2 DMA channel's
 * suspend register, and the FIFO status that Shinobi's two waits poll, each
 * counting its waits */
#define G2_SUSPEND(channel) (*(volatile uint32_t *)(0xa05f781cu + 0x20u * (channel)))
#define G2_FIFO_STATUS (*(volatile uint32_t *)0xa05f688cu)
static volatile uint32_t g_fifo_waits, g_aica_fifo_waits;
static __attribute__((noinline)) void sa2_fifo_g2(void) {
    while (G2_FIFO_STATUS & 0x10u) {}
    g_fifo_waits++;
}
static __attribute__((noinline)) void sa2_fifo_aica(void) {
    while (G2_FIFO_STATUS & 0x01u) {}
    g_aica_fifo_waits++;
}
static void sa2_fifo_wait(void) {
    sa2_fifo_g2();
    sa2_fifo_aica();
}
/* the channels the lock found suspended, and the interrupt state */
static irq_mask_t g_sa2_irq;
static __attribute__((noinline)) uint32_t sa2_lock(void) {
    uint32_t state = 0;
    g_sa2_irq = irq_disable();
    for (uint32_t channel = 0; channel < 4; ++channel) {
        if (G2_SUSPEND(channel) & 1u) state |= 1u << channel;
        G2_SUSPEND(channel) = 1u;
    }
    sa2_fifo_g2();
    return state;
}
static __attribute__((noinline)) void sa2_unlock(uint32_t state) {
    for (uint32_t channel = 0; channel < 4; ++channel)
        if (!(state & (1u << channel))) G2_SUSPEND(channel) = 0;
    irq_restore(g_sa2_irq);
}
static void pio_sa2(uint32_t command, const uint32_t *words, uint32_t count) {
    uint32_t state = sa2_lock();
    volatile uint32_t *to = spu_word(g_ring + (command % SLOTS) * SLOT_BYTES);
    for (uint32_t i = 0; i < count; ++i) {
        if (!(i & 7u)) sa2_fifo_wait();
        to[i] = words[i];
    }
    sa2_fifo_wait();
    *spu_word(g_head) = command + 1u;
    sa2_unlock(state);
}
/* no lock: the FIFO waits alone */
static void pio_bare(uint32_t command, const uint32_t *words, uint32_t count) {
    volatile uint32_t *to = spu_word(g_ring + (command % SLOTS) * SLOT_BYTES);
    for (uint32_t i = 0; i < count; ++i) {
        if (!(i & 7u)) g2_fifo_wait();
        to[i] = words[i];
    }
    g2_fifo_wait();
    *spu_word(g_head) = command + 1u;
}
static void lock_only(void) {
    g2_ctx_t ctx = g2_lock();
    g2_fifo_wait();
    g2_unlock(ctx);
}
/* queue_command's way: a FIFO wait before each eight words, and before the
 * head */
static void pio(uint32_t command, const uint32_t *words, uint32_t count) {
    g2_ctx_t ctx = g2_lock();
    volatile uint32_t *to = spu_word(g_ring + (command % SLOTS) * SLOT_BYTES);
    for (uint32_t i = 0; i < count; ++i) {
        if (!(i & 7u)) g2_fifo_wait();
        to[i] = words[i];
    }
    g2_fifo_wait();
    *spu_word(g_head) = command + 1u;
    g2_unlock(ctx);
}
/* fewer waits: the lock's own wait alone, or with the one before the head */
static void pio_waits(uint32_t command, const uint32_t *words, uint32_t count, bool before_head) {
    g2_ctx_t ctx = g2_lock();
    volatile uint32_t *to = spu_word(g_ring + (command % SLOTS) * SLOT_BYTES);
    for (uint32_t i = 0; i < count; ++i) to[i] = words[i];
    if (before_head) g2_fifo_wait();
    *spu_word(g_head) = command + 1u;
    g2_unlock(ctx);
}
/* a program's work between two commands, some 20 us of it */
static volatile uint32_t g_gap;
static __attribute__((noinline)) void gap(void) {
    for (uint32_t i = 0; i < 400; ++i) g_gap += i;
}
/* the store queues' way: a burst for each 32 bytes, then the head once they
 * have left the queues and the FIFO has drained. held: the caller locked the
 * queues on this slot's address */
static void sq(uint32_t command, const uint32_t *words, uint32_t count, uint32_t *held) {
    uint32_t address = g_ring + (command % SLOTS) * SLOT_BYTES;
    uint32_t *queue = held ? held : sq_lock((void *)(SPU_RAM_BASE + address));
    if (held) queue = (uint32_t *)((uintptr_t)held + (address - g_ring));
    g2_ctx_t ctx = g2_lock();
    for (uint32_t i = 0; i < count; ++i) queue[i] = words[i];
    sq_flush(queue);
    if (count > 8) sq_flush(queue + 8);
    sq_wait();
    g2_fifo_wait();
    *spu_word(g_head) = command + 1u;
    g2_unlock(ctx);
    if (!held) sq_unlock();
}

int main(int, char **) {
    unsigned failures = 0;
    uint64_t total[WAYS] = {0};
    int result = afx_init(firmware, sizeof(firmware));
    g_ring = result ? 0 : afx_mem_alloc(SLOTS * SLOT_BYTES + 32u, 32);
    if (result || !g_ring) {
        printf("COMMANDS_BENCH FAIL init=%d ring=%lu\n", result, (unsigned long)g_ring);
        afx_shutdown();
        return 1;
    }
    g_head = g_ring + SLOTS * SLOT_BYTES;
    printf("COMMANDS_BENCH BEGIN ring=%lu commands=%u rounds=%u firmware=idle\n",
           (unsigned long)g_ring, COMMANDS, ROUNDS);
    for (uint32_t round = 0; round < ROUNDS; ++round) {
        for (uint32_t order = 0; order < WAYS; ++order) {
            uint32_t way = (order + round) % WAYS, words[16];
            uint32_t *held = NULL;
            /* The store queues lose words on the way to sound RAM (run2). */
            if (way == SQ64 || way == SQ32 || way == SQ64_HELD || way == SQ32_HELD) continue;
            if (way == SQ64_HELD || way == SQ32_HELD) held = sq_lock((void *)(SPU_RAM_BASE + g_ring));
            uint64_t spent = 0;
            uint32_t bad_heads = 0, bad_words = 0;
            for (uint32_t base = 0; base < COMMANDS; base += SLOTS) {
                uint64_t begin = timer_ns_gettime64();
                for (uint32_t command = base; command < base + SLOTS; ++command) {
                    fill(words, command, way);
                    if (way >= GAP) gap();
                    if (way == LOCK) lock_only();
                    else if (way == GAP) {}
                    else if (way == LOCK_SA2) sa2_unlock(sa2_lock());
                    else if (way == PIO64_SA2 || way == PIO32_SA2 || way == PIO3_SA2)
                        pio_sa2(command, words, words_of[way]);
                    else if (way == PIO32_BARE) pio_bare(command, words, words_of[way]);
                    else if ((way >= PIO2_ONE && way <= PIO8_MID) || way >= PIO3_ONE_GAP)
                        pio_waits(command, words, words_of[way], way == PIO8_MID);
                    else if (way == PIO64 || way == PIO32 || way >= PIO2) pio(command, words, words_of[way]);
                    else sq(command, words, words_of[way], held);
                }
                spent += timer_ns_gettime64() - begin;
                /* this ring's worth of commands and the head, read back */
                if (!words_of[way]) continue;
                g2_fifo_wait();
                bad_heads += *spu_word(g_head) != base + SLOTS;
                for (uint32_t command = base; command < base + SLOTS; ++command) {
                    fill(words, command, way);
                    for (uint32_t i = 0; i < words_of[way]; ++i)
                        bad_words += *spu_word(g_ring + (command % SLOTS) * SLOT_BYTES + i * 4u) != words[i];
                }
            }
            if (held) sq_unlock();
            total[way] += spent;
            uint32_t ok = !bad_heads && !bad_words;
            printf("COMMANDS_BENCH way=%s round=%u ns_per_command=%llu verified=%u bad_heads=%u bad_words=%u\n",
                   names[way], (unsigned)round, (unsigned long long)(spent / COMMANDS), (unsigned)ok,
                   (unsigned)bad_heads, (unsigned)bad_words);
            failures += !ok;
        }
    }
    for (uint32_t way = 0; way < WAYS; ++way)
        printf("COMMANDS_BENCH MEAN way=%s ns_per_command=%llu\n", names[way],
               (unsigned long long)(total[way] / ((uint64_t)COMMANDS * ROUNDS)));
    /* The same writes with the ARM7 held in reset: what the firmware's own
     * sound RAM traffic costs the bus. The firmware doesn't come back. */
    spu_disable();
    uint64_t off[2] = {0};
    for (uint32_t round = 0; round < ROUNDS; ++round)
        for (uint32_t bare = 0; bare < 2; ++bare) {
            uint32_t words[16];
            uint64_t begin = timer_ns_gettime64();
            for (uint32_t command = 0; command < COMMANDS; ++command) {
                fill(words, command, bare);
                if (bare) pio_bare(command, words, 8);
                else pio(command, words, 8);
            }
            off[bare] += timer_ns_gettime64() - begin;
        }
    printf("COMMANDS_BENCH MEAN way=pio32armoff ns_per_command=%llu\n",
           (unsigned long long)(off[0] / ((uint64_t)COMMANDS * ROUNDS)));
    printf("COMMANDS_BENCH MEAN way=pio32barearmoff ns_per_command=%llu\n",
           (unsigned long long)(off[1] / ((uint64_t)COMMANDS * ROUNDS)));
    printf("COMMANDS_BENCH DONE failures=%u\n", failures);
    return failures ? 1 : 0;
}
