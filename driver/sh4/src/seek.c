/* Rebuilding an instance's state and seeking in it. A source of its own, so
 * a program that calls none of it and lists the library's sources itself
 * need not carry it. */
#include "host_internal.h"

int afx_instance_rebuild(afx_instance_t instance, const afx_restore_channel_t *states,
                         uint32_t state_count, uint32_t stream_position,
                         uint32_t remaining_wait, uint32_t next_deadline, bool run) {
    HOST_GUARD(-AFX_BUSY);
    uint32_t index;
    if (!resolve_instance(instance, &index)) return -AFX_STALE_GENERATION;
    afx_instance_slot_t *slot = &g_instances[index];
    if (slot->pending || slot->status.state != AFX_PAUSED || state_count > slot->required_channels ||
        (state_count && !states)) return -AFX_BAD_COMMAND;
    afx_asset_slot_t *flow = &g_assets[slot->asset_index];
    /* A song's position (AFX_SONG_POSITION) is checked by the ARM7, which
     * reads the song; a pool song resumes with fresh voices. */
    if (flow->flags & AFX_FLAG_SONG) {
        if ((flow->flags & AFX_FLAG_POOL) && state_count) return -AFX_BAD_COMMAND;
    } else if (stream_position < flow->stream_offset ||
               stream_position >= flow->stream_offset + flow->stream_size) return -AFX_BAD_BOUNDS;
    uint32_t seen_low = 0, seen_high = 0;
    for (uint32_t i = 0; i < state_count; ++i) {
        uint32_t local = states[i].local_channel;
        uint32_t bit = 1u << (local & 31u);
        uint32_t *seen = local < 32 ? &seen_low : &seen_high;
        if (local >= slot->required_channels || (*seen & bit)) return -AFX_BAD_COMMAND;
        *seen |= bit;
    }
    uint32_t staging = 0;
    if (state_count) {
        staging = afx_mem_alloc(state_count * sizeof(*states), AFX_UPLOAD_ALIGN);
        if (!staging) return -AFX_NO_AICA_RAM;
        if (afx_mem_upload(staging, states, state_count * sizeof(*states))) {
            (void)afx_mem_free(staging);
            return -AFX_BAD_BOUNDS;
        }
    }
    afx_rebuild_payload_t request = { .states_address = staging, .state_count = state_count,
        .stream_position = stream_position, .remaining_wait = remaining_wait, .next_deadline = next_deadline };
    uint32_t sequence = new_sequence();
    int queued = enqueue(AFX_CMD_REBUILD, instance, sequence,
                         run ? AFX_REBUILD_RUN : 0, &request, sizeof(request));
    if (queued) {
        if (staging) (void)afx_mem_free(staging);
        return queued;
    }
    slot->pending = true;
    slot->staging_addr = staging;
    slot->status.sequence = sequence;
    return AFX_OK;
}
static int checkpoint_states(const afx_asset_slot_t *flow, uint32_t tick,
                             afx_restore_channel_t **states_out, uint32_t *count_out,
                             uint32_t *checkpoint_tick_out, uint32_t *position_out,
                             uint32_t *remaining_out) {
    const uint8_t *data = flow->checkpoints;
    uint32_t size = flow->checkpoints_size;
    if (!data || size < 16) return -AFX_UNSUPPORTED;
    if (afx_read32(data) != AFX_CHECKPOINT_MAGIC) return -AFX_UNSUPPORTED;
    if (afx_read32(data + 4) != AFX_CHECKPOINT_VERSION || afx_read32(data + 12)) return -AFX_BAD_FORMAT;
    uint32_t count = afx_read32(data + 8), cursor = 16, selected = UINT32_MAX, previous = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (cursor > size || size - cursor < 16) return -AFX_BAD_FORMAT;
        uint32_t at = afx_read32(data + cursor), states = afx_read32(data + cursor + 12);
        if ((i && at < previous) || states > flow->required_channels ||
            states > (size - cursor - 16) / sizeof(afx_restore_channel_t)) return -AFX_BAD_FORMAT;
        if (at <= tick) selected = cursor;
        previous = at;
        cursor += 16 + states * sizeof(afx_restore_channel_t);
    }
    if (cursor != size || selected == UINT32_MAX) return -AFX_BAD_FORMAT;
    uint32_t position = afx_read32(data + selected + 4);
    uint32_t remaining = afx_read32(data + selected + 8);
    uint32_t states = afx_read32(data + selected + 12);
    if (position < flow->stream_offset ||
        position >= flow->stream_offset + flow->stream_size) return -AFX_BAD_FORMAT;
    afx_restore_channel_t *out = states ? malloc(states * sizeof(*out)) : NULL;
    if (states && !out) return -AFX_NO_HOST_RAM;
    uint32_t seen_low = 0, seen_high = 0, source = selected + 16;
    for (uint32_t i = 0; i < states; ++i, source += sizeof(*out)) {
        uint32_t local = afx_read32(data + source);
        uint32_t bit = 1u << (local & 31u);
        uint32_t *seen = local < 32 ? &seen_low : &seen_high;
        if (local >= flow->required_channels || (*seen & bit)) { free(out); return -AFX_BAD_FORMAT; }
        *seen |= bit;
        out[i].local_channel = local;
        for (uint32_t field = 0; field < AFX_FIELD_COUNT; ++field)
            out[i].fields[field] = afx_read16(data + source + 4 + field * 2);
        if (!(out[i].fields[AFX_FIELD_CONTROL] & 0x400u)) {
            uint32_t relative = ((out[i].fields[AFX_FIELD_CONTROL] & 0x7fu) << 16) |
                                out[i].fields[AFX_FIELD_SAMPLE_LOW];
            uint32_t slot = 0;
            if (flow->flags & AFX_FLAG_BANKS) {
                slot = relative >> AFX_BANK_SLOT_SHIFT;
                relative &= AFX_BANK_SLOT_OFFSET_MASK;
            }
            afx_asset_t bank = flow_bank((uint32_t)(flow - g_assets), slot);
            const afx_asset_slot_t *samples = flow;
            if (slot && !bank) { free(out); return -AFX_BAD_FORMAT; }
            if (bank) {
                uint32_t dependency;
                if (!resolve_asset(bank, &dependency) ||
                    !g_assets[dependency].sample_bank) { free(out); return -AFX_BAD_FORMAT; }
                samples = &g_assets[dependency];
            }
            if (relative >= samples->size || samples->addr > g_asset_limit - relative) {
                free(out); return -AFX_BAD_FORMAT;
            }
        }
    }
    *states_out = out; *count_out = states; *checkpoint_tick_out = afx_read32(data + selected);
    *position_out = position; *remaining_out = remaining;
    return AFX_OK;
}
int afx_instance_seek_checkpoint(afx_instance_t instance, uint32_t tick, uint32_t *out_tick) {
    HOST_GUARD(-AFX_BUSY);
    uint32_t index;
    if (!resolve_instance(instance, &index)) return -AFX_STALE_GENERATION;
    afx_instance_slot_t *slot = &g_instances[index];
    if (slot->pending || slot->status.state != AFX_PAUSED) return -AFX_BUSY;
    afx_restore_channel_t *states;
    uint32_t checkpoint_tick, count, position, remaining;
    int result = checkpoint_states(&g_assets[slot->asset_index], tick, &states, &count,
                                   &checkpoint_tick, &position, &remaining);
    if (result) return result;
    result = afx_instance_rebuild(instance, states, count, position, remaining,
                                  afx_status_timer_ticks() + 1u, true);
    free(states);
    if (!result && out_tick) *out_tick = checkpoint_tick;
    return result;
}
int afx_instance_seek(afx_instance_t instance, uint32_t tick) {
    return afx_instance_seek_checkpoint(instance, tick, NULL);
}
int afx_song_seek(afx_instance_t instance, uint32_t order_position) {
    uint32_t index;
    {
        HOST_GUARD(-AFX_BUSY);
        if (!resolve_instance(instance, &index)) return -AFX_STALE_GENERATION;
        afx_instance_slot_t *slot = &g_instances[index];
        if (!(g_assets[slot->asset_index].flags & AFX_FLAG_SONG)) return -AFX_UNSUPPORTED;
        if (slot->pending || slot->status.state != AFX_PAUSED) return -AFX_BUSY;
        if (order_position >= AFX_SONG_MAX_ORDER) return -AFX_BAD_BOUNDS;
    }
    return afx_instance_rebuild(instance, NULL, 0, AFX_SONG_POSITION(order_position, 0), 0,
                                afx_status_timer_ticks() + 1u, true);
}
