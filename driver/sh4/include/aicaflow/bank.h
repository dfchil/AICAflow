#ifndef AICAFLOW_BANK_H
#define AICAFLOW_BANK_H

#include <stdint.h>

#include <aicaflow/host.h>

#ifdef __cplusplus
extern "C" {
#endif

/* AFB is deliberately just an identity and one contiguous sample payload.
 * Sample descriptions belong to the offline authoring tool: an AFX setup has
 * the AICA register values and a bank-relative byte address already. */
/* AFC is a host-only seek index. Its payload is never uploaded to AICA or
 * interpreted by ARM7; it is tied to the exact ABI-7 control_id and AFB id. */
typedef struct {
    uint32_t low; /* Low 32 bits of the authored 64-bit bank identity. */
    uint32_t high; /* High 32 bits of the authored 64-bit bank identity. */
} afx_bank_id_t;

typedef struct {
    afx_asset_t asset; /* Handle owning the uploaded AFB payload, or AFX_ASSET_INVALID. */
    afx_bank_id_t id; /* Authored bank identity matched against dependent AFX/AFC files. */
    uint32_t bytes; /* Logical payload length in bytes, excluding the file header. */
} afx_bank_t;

/* The input is an AFB file. Its header is always little-endian, even on a
 * host where the C struct representation differs. The complete payload is
 * allocated once in AICA RAM; no sample views or lookup table are created.
 *
 * Load banks from one thread at a time. Other threads may make other AICAflow
 * calls while afx_bank_load_file runs: it waits out the driver lock they take,
 * and it does not hold that lock while it reads the file. */
int afx_bank_load_memory(afx_bank_t *bank, const void *data, uint32_t size);
/* Not in a library built with AFX_NO_FILE_IO, nor is afx_flow_seek_index_load_file(). */
int afx_bank_load_file(afx_bank_t *bank, const char *path);
int afx_bank_release(afx_bank_t *bank);

/* Uploads one sample-free version-7 AFX flow unchanged and validates sample
 * ranges against bank. A zero bank identity is valid only for a no-sample flow and uses a
 * null bank pointer. The flow retains the bank until it is freed, but retains
 * no SH-4 copy of the image. The caller may release data after this returns. */
int afx_bank_flow_upload(const afx_bank_t *bank, const void *data, uint32_t size,
                         afx_asset_t *out_flow);
/* As afx_bank_flow_upload(), for a flow with AFX_FLAG_BANKS that plays from
 * several banks: banks[i] fills bank slot i and must carry the identity the
 * file gives that slot, and count must be the file's afx_file_bank_count().
 * The flow retains every bank until it is freed. A single bank, or none, may
 * also go through this call. banks[i] past slot 0 may be NULL: that slot
 * starts empty, and afx_flow_bank_bind() fills it later. */
int afx_flow_upload(const afx_bank_t *const banks[], uint32_t count, const void *data,
                    uint32_t size, afx_asset_t *out_flow);
/* Empty and fill a bank slot (1 and up) of an AFX_FLAG_BANKS flow, also while
 * it plays, so a song can change the samples it plays from as it goes on: one
 * bank serves its first part, another its last, in the same AICA RAM.
 *
 * afx_flow_bank_unbind() empties slot: from then on the firmware (ABI 17)
 * skips each NOTE that plays from it, and the flow gives up its reference, so
 * a released bank is freed now. Voices already playing from the bank go on
 * reading its memory: free or overwrite it only once they have ended.
 * An empty slot is no error.
 *
 * afx_flow_bank_bind() fills an empty slot with bank, which must carry the
 * identity the file gives the slot and hold every sample the flow plays from
 * it; the flow retains it until it is unbound or the flow is freed. Its NOTEs
 * play from the next one on; -AFX_BUSY while the slot holds a bank.
 * A flow seeks only while every slot it plays from holds its bank. */
int afx_flow_bank_unbind(afx_asset_t flow, uint32_t slot);
int afx_flow_bank_bind(afx_asset_t flow, uint32_t slot, const afx_bank_t *bank);

/* Attach an optional AFC seek index before activating flow. Normal playback
 * never needs it. A mismatched flow or bank identity is rejected. */
int afx_flow_seek_index_load_memory(afx_asset_t flow, const void *data, uint32_t size);
int afx_flow_seek_index_load_file(afx_asset_t flow, const char *path);

#ifdef __cplusplus
}
#endif

#endif
