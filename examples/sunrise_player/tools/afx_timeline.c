/* afx_timeline FLOW.afx: print a flow's notes and key-offs for bank_swap.py.
 *   T ticks_per_second
 *   N seconds channel setup address env_dr pitch total_level loop_start loop_end control
 *   K seconds channel
 *   E seconds
 * address is bank-relative with the slot bits; env_dr is the note's own value
 * when the NOTE carries one (a profile override), else its setup's. */
#include <aicaflow/codec.h>
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    if (argc != 2) return 2;
    FILE *f = fopen(argv[1], "rb"); if (!f) return 1;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc(n); if (fread(d, 1, n, f) != (size_t)n) return 1; fclose(f);
    afx_file_header_t h;
    if (afx_file_validate_layout(d, (uint32_t)n, &h)) { fprintf(stderr, "not a flow\n"); return 1; }
    const uint8_t *image = d + h.image_offset, *p = image + h.stream_offset;
    uint32_t left = h.stream_size;
    double rate = (double)h.tick_rate_num / h.tick_rate_den;
    uint64_t t = 0;
    printf("T %.6f\n", rate);
    while (left) {
        afx_event_t e;
        if (afx_decode_event(p, left, &e)) { fprintf(stderr, "bad event at %u\n", (unsigned)(p - image)); return 1; }
        if (e.opcode >= AFX_OP_WAIT8 && e.opcode <= AFX_OP_WAIT32) t += e.wait;
        else if (e.opcode == AFX_OP_NOTE) {
            const uint8_t *s = image + e.setup * AFX_SETUP_BYTES;
            uint16_t control = afx_read16(s + 2 * AFX_FIELD_CONTROL), low = afx_read16(s + 2 * AFX_FIELD_SAMPLE_LOW);
            uint16_t pitch = afx_read16(s + 2 * AFX_FIELD_PITCH), tl = afx_read16(s + 2 * AFX_FIELD_TOTAL_LEVEL);
            uint16_t lsa = afx_read16(s + 2 * AFX_FIELD_LOOP_START), lea = afx_read16(s + 2 * AFX_FIELD_LOOP_END);
            const uint8_t *v = e.values;
            uint16_t rr_note = 0; int has_rr = 0;
            for (uint32_t field = 0; field < AFX_FIELD_COUNT; ++field) {
                if (!(e.mask & (1u << field))) continue;
                if (field == AFX_FIELD_CONTROL) control = afx_read16(v);
                if (field == AFX_FIELD_SAMPLE_LOW) low = afx_read16(v);
                if (field == AFX_FIELD_PITCH) pitch = afx_read16(v);
                if (field == AFX_FIELD_TOTAL_LEVEL) tl = afx_read16(v);
                if (field == AFX_FIELD_ENV_DR) rr_note = afx_read16(v), has_rr = 1;
                v += 2;
            }
            uint32_t address = ((uint32_t)(control & 0x7fu) << 16) | low;
            uint16_t rr = has_rr ? rr_note : afx_read16(s + 2 * AFX_FIELD_ENV_DR);
            printf("N %.6f %u %u %u %u %u %u %u %u %u\n", t / rate, e.channel, e.setup, address, rr, pitch, tl, lsa, lea, control);
        } else if (e.opcode == AFX_OP_KEYOFF) printf("K %.6f %u\n", t / rate, e.channel);
        else if (e.opcode == AFX_OP_END) { printf("E %.6f\n", t / rate); break; }
        p += e.bytes; left -= e.bytes;
    }
    return 0;
}
