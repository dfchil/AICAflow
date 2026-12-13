/* Shared by the shim headers: the SH4 library built for a PC or a browser
 * calls these instead of KOS. Every name has the afx_host_ prefix, so the
 * library defines no KOS symbol. */
#ifndef AICAFLOW_HOST_PLATFORM_SHIM_H
#define AICAFLOW_HOST_PLATFORM_SHIM_H

#include <stddef.h>
#include <stdint.h>

#ifndef AFX_HOST_THREADS
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
#define AFX_HOST_THREADS 0
#else
#define AFX_HOST_THREADS 1
#endif
#endif

uint32_t afx_host_g2_read_32(uintptr_t address);
void afx_host_g2_write_32(uintptr_t address, uint32_t value);

/* A host on the console's own bus may set AFX_HOST_G2_LOCK to 1. The library
 * then locks the bus once around each run of accesses that must not be split,
 * such as a command's words and its queue head, as KOS's g2_lock_scoped() does,
 * where each afx_host_g2_ call above locks it by itself.
 *
 * afx_host_g2_lock() returns with the bus to itself: no interrupt handler runs,
 * no G2 DMA moves, and the bus's FIFO is empty. What it returns is everything
 * afx_host_g2_unlock() needs to put back what it found: the interrupt mask, and
 * which DMA channels were already suspended. AFX_HOST_G2_STATE names its type,
 * uint32_t unless the host defines another.
 *
 * While it holds the lock, the library calls only afx_host_g2_read_32_raw(),
 * afx_host_g2_write_32_raw() and afx_host_g2_fifo_wait(), and never locks
 * again. A raw access is one bus access of 32 bits, with no lock of its own.
 * afx_host_g2_fifo_wait() returns once the bus's FIFO and the AICA's are empty;
 * the library calls it before every eighth word it writes. It may also call it
 * without the lock. */
#ifndef AFX_HOST_G2_LOCK
#define AFX_HOST_G2_LOCK 0
#endif
#if AFX_HOST_G2_LOCK
#ifndef AFX_HOST_G2_STATE
#define AFX_HOST_G2_STATE uint32_t
#endif
typedef AFX_HOST_G2_STATE afx_host_g2_state_t;
afx_host_g2_state_t afx_host_g2_lock(void);
void afx_host_g2_unlock(afx_host_g2_state_t state);
uint32_t afx_host_g2_read_32_raw(uintptr_t address);
void afx_host_g2_write_32_raw(uintptr_t address, uint32_t value);
void afx_host_g2_fifo_wait(void);
#endif
void afx_host_spu_disable(void);
void afx_host_spu_enable(void);
void afx_host_spu_memload(uintptr_t address, const void *source, size_t size);
void afx_host_spu_memset(uintptr_t address, uint32_t value, size_t size);
typedef void (*afx_host_dma_callback_t)(void *data);
int afx_host_spu_dma_transfer(const void *source, uintptr_t address, size_t size, int block,
                              afx_host_dma_callback_t callback, void *data);
typedef void (*afx_host_asic_handler_t)(uint32_t code, void *data);
int afx_host_asic_request_threaded_handler(uint16_t code, afx_host_asic_handler_t handler, void *data,
                                           void (*ack_and_mask)(uint16_t), void (*unmask)(uint16_t));
void afx_host_asic_remove_handler(uint16_t code);
void afx_host_asic_enable(uint16_t code, uint8_t level);
void afx_host_asic_disable(uint16_t code, uint8_t level);
void afx_host_thd_pass(void);
void afx_host_thd_sleep(uint32_t milliseconds);
uint64_t afx_host_timer_ms_gettime64(void);

/* A host on a console, whose afx_host_timer_ms_gettime64() counts the
 * console's real milliseconds, each in turn, may set AFX_HOST_STREAM_CLOCK_MS,
 * to 64 as on KOS. A stream then reads the firmware's clock over the bus once
 * in that many milliseconds and works it out from the timer in between, where
 * it otherwise reads it in every call. The timer is then called from a stream
 * transfer's interrupt too. The library checks it against the clock's
 * readings, and reads the clock in every call while they disagree. A PC keeps
 * 0: its software AICA runs with the renderer, not with the timer. */
#ifndef AFX_HOST_STREAM_CLOCK_MS
#define AFX_HOST_STREAM_CLOCK_MS 0
#endif

#endif
