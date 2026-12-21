/* Plays a flow, or an AFM song, through the host backend and writes what it renders as a WAV:
 * the real firmware and SH4 library on the software AICA.
 *
 *   afx_render [-s seconds] [-g gain] [-f firmware.drv] [--room feedback,damping,wet_q8]
 *              [--coef index=value]... [--swap seconds:out_slot:in_slot]...
 *              [bank.afb]... flow.afx|song.afm out.wav
 *
 * The banks are those the flow plays from, one file for each of its bank
 * slots (up to AFX_MAX_FLOW_BANKS), in any order: each fills the slot whose
 * identity it carries. A flow without samples takes none.
 *
 * --room installs afx_dsp_program_room() as the DSP scene; --coef then
 * overrides its coefficients, as a program tuning a preset would.
 *
 * --swap plays a song whose banks take turns in the same AICA RAM: in_slot's
 * bank is not loaded at the start, and at seconds the renderer empties
 * out_slot (afx_flow_bank_unbind), releases its bank, loads in_slot's bank
 * file and fills in_slot with it (afx_flow_bank_bind). */
#include <aicaflow/bank.h>
#include <aicaflow/codec.h>
#include <aicaflow/dsp.h>
#include <aicaflow/host.h>
#include <aicaflow/host_audio.h>
#include <aicaflow/song.h>

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *read_file(const char *path, uint32_t *size) {
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;
    fseek(file, 0, SEEK_END);
    long length = ftell(file);
    fseek(file, 0, SEEK_SET);
    void *data = length > 0 ? aligned_alloc(32, ((size_t)length + 31) & ~(size_t)31) : NULL;
    if (data && fread(data, 1, (size_t)length, file) != (size_t)length) { free(data); data = NULL; }
    fclose(file);
    *size = (uint32_t)length;
    return data;
}

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

/* A flow's header, or a song's in a flow header's terms, for its bank slots. */
static bool bank_header(const void *data, uint32_t size, afx_file_header_t *out) {
    if (size >= 4 && !memcmp(data, "AFM1", 4)) {
        afx_song_header_t song;
        if (afx_song_validate_layout(data, size, &song, NULL)) return false;
        *out = (afx_file_header_t){ .flags = song.flags, .bank_id_low = song.bank_id_low,
                                    .bank_id_high = song.bank_id_high, .banks_offset = song.banks_offset };
        return true;
    }
    return !afx_file_validate_layout(data, size, out);
}

static volatile int ended;
static void on_end(afx_instance_t instance, const afx_instance_status_t *status, void *user) {
    (void)instance; (void)status; (void)user;
    ended = 1;
}

int main(int argc, char **argv) {
    const char *firmware_path = AFX_RENDER_FIRMWARE;
    double seconds = 30;
    int gain = 255;
    bool room = false;
    int room_feedback = 0, room_damping = 0, room_wet = 0;
    int coef_index[64], coef_value[64], coefs = 0;
    struct { double at; unsigned out, in; bool done; } swaps[4];
    int swap_count = 0;
    bool tail = false; /* --tail: render on past the flow's end, to -s seconds */
    int arg = 1;
    for (; arg < argc && argv[arg][0] == '-'; ++arg) {
        if (!strcmp(argv[arg], "-s") && arg + 1 < argc) seconds = atof(argv[++arg]);
        else if (!strcmp(argv[arg], "-g") && arg + 1 < argc) gain = atoi(argv[++arg]);
        else if (!strcmp(argv[arg], "-f") && arg + 1 < argc) firmware_path = argv[++arg];
        else if (!strcmp(argv[arg], "--room") && arg + 1 < argc &&
                 sscanf(argv[++arg], "%d,%d,%d", &room_feedback, &room_damping, &room_wet) == 3) room = true;
        else if (!strcmp(argv[arg], "--tail")) tail = true;
        else if (!strcmp(argv[arg], "--swap") && arg + 1 < argc && swap_count < 4 &&
                 sscanf(argv[++arg], "%lf:%u:%u", &swaps[swap_count].at, &swaps[swap_count].out,
                        &swaps[swap_count].in) == 3) swaps[swap_count++].done = false;
        else if (!strcmp(argv[arg], "--coef") && arg + 1 < argc && coefs < 64 &&
                 sscanf(argv[++arg], "%d=%d", &coef_index[coefs], &coef_value[coefs]) == 2) ++coefs;
        else { fprintf(stderr, "afx_render: bad option %s\n", argv[arg]); return 2; }
    }
    int files = argc - arg - 2;
    if (files < 0 || files > (int)AFX_MAX_FLOW_BANKS) {
        fprintf(stderr, "usage: afx_render [-s seconds] [-g gain] [-f firmware.drv] [--room fb,damping,wet_q8] "
                        "[--coef index=value]... [bank.afb]... flow.afx|song.afm out.wav\n");
        return 2;
    }
    const char *flow_path = argv[argc - 2], *out_path = argv[argc - 1];
    uint32_t firmware_size, flow_size;
    void *firmware = read_file(firmware_path, &firmware_size);
    void *flow_data = read_file(flow_path, &flow_size);
    if (!firmware || !flow_data) { fprintf(stderr, "afx_render: cannot read the firmware or flow\n"); return 1; }
    bool song = flow_size >= 4 && !memcmp(flow_data, "AFM1", 4);
    afx_file_header_t flow_header;
    if (!bank_header(flow_data, flow_size, &flow_header)) {
        fprintf(stderr, "afx_render: %s is not a flow or song\n", flow_path);
        return 1;
    }
    int result = afx_init(firmware, firmware_size);
    if (result) { fprintf(stderr, "afx_render: afx_init %d\n", result); return 1; }
    if (room) {
        afx_dsp_program_t program;
        result = afx_dsp_program_room(&program, (int16_t)room_feedback, (int16_t)room_damping, false,
                                      (int16_t)room_wet, false);
        for (int i = 0; !result && i < coefs; ++i)
            result = afx_dsp_program_coefficient(&program, (uint8_t)coef_index[i], (int16_t)(coef_value[i] & ~7));
        if (!result) result = afx_dsp_scene_program(&program, sizeof(program));
        if (result) { fprintf(stderr, "afx_render: room %d\n", result); return 1; }
    }
    afx_bank_t loaded[AFX_MAX_FLOW_BANKS] = {0};
    const afx_bank_t *banks[AFX_MAX_FLOW_BANKS] = {0};
    bool used[AFX_MAX_FLOW_BANKS] = {0};
    uint32_t file_low[AFX_MAX_FLOW_BANKS], file_high[AFX_MAX_FLOW_BANKS];
    int late_file[AFX_MAX_FLOW_BANKS]; /* A swapped-in slot's bank file, loaded at its swap. */
    /* With swaps, the shared banks load after the flow and are bound to it:
     * the bank swapped out is then last in AICA RAM, and its room joins the
     * free space after it for a bigger bank to come in. */
    int bind_file[AFX_MAX_FLOW_BANKS];
    for (int i = 0; i < files; ++i) {
        uint32_t bytes;
        uint8_t *head = read_file(argv[arg + i], &bytes);
        if (!head || bytes < 16) { fprintf(stderr, "afx_render: cannot read %s\n", argv[arg + i]); return 1; }
        file_low[i] = head[8] | head[9] << 8 | head[10] << 16 | (uint32_t)head[11] << 24;
        file_high[i] = head[12] | head[13] << 8 | head[14] << 16 | (uint32_t)head[15] << 24;
        free(head);
    }
    uint32_t slots = afx_file_bank_count(flow_data, &flow_header);
    for (uint32_t slot = 0; slot < slots; ++slot) {
        uint32_t low, high;
        bool late = false;
        for (int s = 0; s < swap_count; ++s) late |= swaps[s].in == slot;
        late_file[slot] = -1; bind_file[slot] = -1;
        afx_file_bank_identity(flow_data, &flow_header, slot, &low, &high);
        for (int i = 0; late_file[slot] < 0 && !banks[slot] && i < files; ++i)
            if (!used[i] && file_low[i] == low && file_high[i] == high) {
                used[i] = true;
                if (late) { late_file[slot] = i; break; }
                if (swap_count && slot) { bind_file[slot] = i; break; }
                result = afx_bank_load_file(&loaded[i], argv[arg + i]);
                if (result) { fprintf(stderr, "afx_render: cannot load %s (%d)\n", argv[arg + i], result); return 1; }
                banks[slot] = &loaded[i];
            }
        if (!banks[slot] && (late_file[slot] >= 0 || bind_file[slot] >= 0)) continue;
        if (!banks[slot]) {
            fprintf(stderr, "afx_render: no bank file for slot %u, identity %08x%08x\n", slot, high, low);
            return 1;
        }
    }
    for (int i = 0; i < files; ++i)
        if (!used[i]) {
            fprintf(stderr, "afx_render: %s fills none of the flow's bank slots\n", argv[arg + i]);
            return 1;
        }
    afx_asset_t flow;
    afx_instance_t instance;
    /* An AFM song plays as a flow does, through its instance. */
    result = song ? afx_song_load(banks, slots, flow_data, flow_size, &flow)
                  : afx_flow_upload(banks, slots, flow_data, flow_size, &flow);
    for (uint32_t slot = 1; !result && slot < slots; ++slot) {
        if (bind_file[slot] < 0) continue;
        result = afx_bank_load_file(&loaded[bind_file[slot]], argv[arg + bind_file[slot]]);
        if (!result) result = afx_flow_bank_bind(flow, slot, &loaded[bind_file[slot]]);
        if (!result) banks[slot] = &loaded[bind_file[slot]];
    }
    afx_set_end_callback(on_end, NULL);
    if (!result) result = afx_instance_activate(flow, &instance);
    if (!result && gain != 255) result = afx_instance_gain(instance, (uint8_t)gain);
    if (result) { fprintf(stderr, "afx_render: load/activate %d\n", result); return 1; }

    FILE *out = fopen(out_path, "wb");
    if (!out) { fprintf(stderr, "afx_render: cannot write %s\n", out_path); return 1; }
    uint8_t header[44] = {0};
    fwrite(header, 1, sizeof(header), out);
    uint32_t rate = afx_host_audio_rate(), total = (uint32_t)(seconds * rate), frames = 0;
    int16_t buffer[2 * 1024];
    long peak = 0, clipped = 0;
    while (frames < total && (!ended || tail)) {
        uint32_t n = total - frames < 1024 ? total - frames : 1024;
        for (int s = 0; s < swap_count; ++s) {
            if (swaps[s].done || frames < swaps[s].at * rate) continue;
            unsigned o = swaps[s].out, in = swaps[s].in;
            swaps[s].done = true;
            if (o >= slots || in >= slots || late_file[in] < 0 || !banks[o]) {
                fprintf(stderr, "afx_render: bad --swap %u:%u\n", o, in); return 1;
            }
            uint32_t out_addr = afx_asset_addr(banks[o]->asset);
            afx_bank_t *gone = (afx_bank_t *)banks[o];
            result = afx_flow_bank_unbind(flow, o);
            if (!result) result = afx_bank_release(gone);
            banks[o] = NULL;
            afx_bank_t *next = &loaded[late_file[in]];
            if (!result) result = afx_bank_load_file(next, argv[arg + late_file[in]]);
            if (!result) result = afx_flow_bank_bind(flow, in, next);
            if (result) { fprintf(stderr, "afx_render: swap at %.2f s: %d\n", swaps[s].at, result); return 1; }
            banks[in] = next;
            printf("swap at %.2f s: slot %u (bank at 0x%06x) out, slot %u in at 0x%06x, %u bytes\n",
                   (double)frames / rate, o, out_addr, in, afx_asset_addr(next->asset), next->bytes);
        }
        afx_host_audio_render(buffer, n);
        for (uint32_t i = 0; i < 2 * n; ++i) {
            long v = labs((long)buffer[i]);
            if (v > peak) peak = v;
            if (v >= 32767) ++clipped;
        }
        fwrite(buffer, 4, n, out);
        frames += n;
    }
    memcpy(header, "RIFF", 4); put32(header + 4, 36 + frames * 4);
    memcpy(header + 8, "WAVEfmt ", 8); put32(header + 16, 16); put16(header + 20, 1); put16(header + 22, 2);
    put32(header + 24, rate); put32(header + 28, rate * 4); put16(header + 32, 4); put16(header + 34, 16);
    memcpy(header + 36, "data", 4); put32(header + 40, frames * 4);
    fseek(out, 0, SEEK_SET);
    fwrite(header, 1, sizeof(header), out);
    fclose(out);
    printf("%s: %.1f s%s, peak %ld, clipped samples %ld\n", out_path, (double)frames / rate,
           ended ? " (the flow ended)" : "", peak, clipped);
    if (!ended) (void)afx_instance_stop(instance);
    afx_shutdown();
    return 0;
}
