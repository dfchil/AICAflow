#ifndef AICAFLOW_HOST_SHIM_G2BUS_H
#define AICAFLOW_HOST_SHIM_G2BUS_H
#include "../platform_shim.h"
#define g2_read_32(address) afx_host_g2_read_32(address)
#define g2_write_32(address, value) afx_host_g2_write_32((address), (value))
#if AFX_HOST_G2_LOCK
/* The host's lock and raw accesses (platform_shim.h), as KOS's. */
#define g2_read_32_raw(address) afx_host_g2_read_32_raw(address)
#define g2_write_32_raw(address, value) afx_host_g2_write_32_raw((address), (value))
static inline void afx_host_g2_unlock_scoped(afx_host_g2_state_t *state) {
    afx_host_g2_unlock(*state);
}
#define AFX_G2_LOCK_NAME_(line) afx_g2_lock_##line
#define AFX_G2_LOCK_NAME(line) AFX_G2_LOCK_NAME_(line)
#define g2_lock_scoped()                                \
    afx_host_g2_state_t AFX_G2_LOCK_NAME(__LINE__)      \
        __attribute__((cleanup(afx_host_g2_unlock_scoped))) = afx_host_g2_lock()
static inline void g2_fifo_wait(void) { afx_host_g2_fifo_wait(); }
#else
/* Each access locks the bus by itself, so the library takes no lock and
 * waits on no FIFO. */
#define g2_read_32_raw(address) afx_host_g2_read_32(address)
#define g2_write_32_raw(address, value) afx_host_g2_write_32((address), (value))
#define g2_lock_scoped() ((void)0)
static inline void g2_fifo_wait(void) {}
#endif
#endif
