#include "host_internal.h"

typedef union { uint8_t bytes[AFX_CHANNEL_MAP_ENTRIES]; uint32_t words[AFX_CHANNEL_MAP_ENTRIES / 4]; } channel_map_t;
/* The maps as the arenas in AICA RAM hold them: only the SH-4 writes there,
 * and a released map's entries stay. */
static channel_map_t g_map_held[AFX_CHANNEL_MAP_ARENAS];
void maps_reset(void) {
    memset(g_map_used, 0, sizeof(g_map_used));
    memset(g_map_held, 0xff, sizeof(g_map_held));
    for (uint32_t arena = 0; arena < AFX_CHANNEL_MAP_ARENAS; ++arena)
        upload_words(AFX_CHANNEL_MAP_ARENA_ADDR + arena * AFX_CHANNEL_MAP_ARENA_SIZE,
                     g_map_held[arena].bytes, AFX_CHANNEL_MAP_ARENA_SIZE);
}
static uint64_t allocate_channels(uint8_t count) {
    if (!count || count > 64) return 0;
    uint64_t left = g_available_channels;
    for (; count && left; --count) left &= left - 1u; /* Without its lowest. */
    if (count) return 0;
    uint64_t picked = g_available_channels ^ left;
    g_available_channels = left;
    return picked;
}
/* A map as it goes into an arena: the channels in rising order, then 0xff
 * to the end of its last word. */
static void map_build(channel_map_t *map, uint32_t reserved, uint64_t channels) {
    for (uint32_t word = 0; word < reserved / 4u; ++word) map->words[word] = UINT32_MAX;
    uint32_t local = 0;
    for (; channels; channels &= channels - 1u) map->bytes[local++] = (uint8_t)afx_lowest_slot(channels);
}
static bool map_same(const channel_map_t *map, uint32_t arena, uint32_t offset, uint32_t reserved) {
    for (uint32_t word = 0; word < reserved / 4u; ++word)
        if (g_map_held[arena].words[offset / 4u + word] != map->words[word]) return false;
    return true;
}
/* Reserves room for the map and says whether the arena holds these very
 * entries there already, as it does when a sound that takes the same
 * channels as one before it gets that one's place. Among the smallest maps'
 * places, all of one size, a free one that holds them goes before the first
 * free one. Small maps may spill into the other arenas, so 64 one-channel
 * flows still fit. */
static bool map_allocate(uint8_t count, const channel_map_t *map, uint32_t *address,
                         uint8_t *arena_out, uint8_t *offset_out, bool *held) {
    uint8_t arena = count <= 4 ? 0 : count <= 8 ? 1 : count <= 16 ? 2 : count <= 32 ? 3 : 4;
    /* Reserve whole words: upload and release must not touch a neighbouring map. */
    uint32_t reserved = align_up(count, AFX_CHANNEL_MAP_ALLOC_ALIGN);
    uint64_t needed = reserved == 64 ? UINT64_MAX : (UINT64_C(1) << reserved) - 1u;
    for (uint32_t attempt = 0; attempt < AFX_CHANNEL_MAP_ARENAS; ++attempt,
         arena = (arena + 1u) % AFX_CHANNEL_MAP_ARENAS) {
        uint32_t found = AFX_CHANNEL_MAP_ENTRIES;
        *held = false;
        for (uint32_t offset = 0; offset + reserved <= AFX_CHANNEL_MAP_ENTRIES;
             offset += AFX_CHANNEL_MAP_ALLOC_ALIGN) {
            if (g_map_used[arena] & (needed << offset)) continue;
            bool same = map_same(map, arena, offset, reserved);
            if (!same && found != AFX_CHANNEL_MAP_ENTRIES) continue;
            found = offset;
            *held = same;
            if (same || attempt || arena) break; /* First fit elsewhere. */
        }
        if (found == AFX_CHANNEL_MAP_ENTRIES) continue;
        g_map_used[arena] |= needed << found;
        *address = AFX_CHANNEL_MAP_ARENA_ADDR + arena * AFX_CHANNEL_MAP_ARENA_SIZE +
                   found * AFX_CHANNEL_MAP_ENTRY_BYTES;
        *arena_out = arena;
        *offset_out = (uint8_t)found;
        return true;
    }
    return false;
}
/* Writes a map that the arena doesn't hold, by a caller holding
 * g2_lock_scoped(): the command that reads it is queued under the same
 * lock, after it. */
static void map_upload_locked(const channel_map_t *map, uint32_t address, uint32_t arena,
                              uint32_t offset, uint32_t reserved) {
    for (uint32_t word = 0; word < reserved / 4u; ++word) {
        if (!(word & 7u)) g2_fifo_wait();
        g2_write_32_raw(g_spu_base + address + word * 4u, map->words[word]);
        g_map_held[arena].words[offset / 4u + word] = map->words[word];
    }
}
static void map_release(const afx_instance_slot_t *slot) {
    if (!slot->required_channels) return;
    uint32_t reserved = align_up(slot->required_channels, AFX_CHANNEL_MAP_ALLOC_ALIGN);
    uint64_t mask = reserved == 64 ? UINT64_MAX : (UINT64_C(1) << reserved) - 1u;
    /* No live context refers to a released map, and activation uploads a
     * complete map before ARM7 reads it, so the old entries can stay. */
    g_map_used[slot->map_arena] &= ~(mask << slot->map_offset);
}
bool resolve_instance(afx_instance_t instance, uint32_t *index) {
    if (!instance || !index) return false;
    uint32_t raw = instance & 0xffffu;
    if (!raw || raw > AFX_MAX_FLOW_SLOTS) return false;
    afx_instance_slot_t *slot = &g_instances[raw - 1u];
    if (!slot->live || slot->generation != AFX_HANDLE_GENERATION(instance)) return false;
    *index = raw - 1u;
    return true;
}
void release_instance_preserving_generation(uint32_t index) {
    afx_instance_slot_t *slot = &g_instances[index];
    uint16_t generation = afx_next_instance_generation(slot->generation);
    uint32_t asset_index = slot->asset_index;
    if (slot->staging_addr) (void)free_allocation(slot->staging_addr);
    if (slot->runtime_addr) (void)free_allocation(slot->runtime_addr);
    if (slot->ending && !slot->ending_queued) --g_endings_held;
    g_available_channels |= slot->channel_mask;
    map_release(slot);
    memset(slot, 0, sizeof(*slot));
    slot->generation = generation;
    g_live_slots &= ~(UINT64_C(1) << index);
    g_recycles_held &= ~(UINT64_C(1) << index);
    /* Last: it may free a released flow, and that flow's released bank. */
    asset_unreference(asset_index);
}

/* What one activation takes on the SH-4 side, reserved before anything is queued. */
typedef struct {
    uint32_t asset_index, index, map_address, bank_base, bank_bytes, runtime;
    uint64_t channels;
    uint8_t count, arena, offset;
    bool map_held; /* The arena holds the map's entries already. */
    channel_map_t map;
} activation_plan_t;
static int activation_reserve(afx_asset_t asset, activation_plan_t *plan) {
    uint32_t asset_index;
    if (!resolve_asset(asset, &asset_index) || !g_assets[asset_index].flow ||
        g_assets[asset_index].release_wanted) return -AFX_INVALID_HANDLE;
    afx_asset_slot_t *flow = &g_assets[asset_index];
    uint32_t bank_base = 0, bank_bytes = 0;
    if (flow->bank) {
        uint32_t bank_index;
        if (!resolve_asset(flow->bank, &bank_index) ||
            !g_assets[bank_index].sample_bank) return -AFX_BAD_SAMPLE;
        bank_base = g_assets[bank_index].addr;
        bank_bytes = g_assets[bank_index].size;
        if ((bank_base & 31u) || bank_base >= AFX_AICA_RAM_SIZE) return -AFX_BAD_SAMPLE;
    }
    /* Work that coincides across instances is not refused: the ARM7 executor
     * runs every due event, key-on last, and reports how late it was. */
    uint8_t count = (uint8_t)flow->required_channels;
    if (!~g_live_slots) return -AFX_NO_FLOW_SLOTS;
    uint32_t index = afx_lowest_slot(~g_live_slots);
    uint64_t channels = allocate_channels(count);
    if (!channels) return -AFX_NO_CHANNELS;
    uint32_t map_address; uint8_t arena, offset;
    bool map_held;
    map_build(&plan->map, align_up(count, AFX_CHANNEL_MAP_ALLOC_ALIGN), channels);
    if (!map_allocate(count, &plan->map, &map_address, &arena, &offset, &map_held)) {
        g_available_channels |= channels;
        return -AFX_NO_FLOW_SLOTS;
    }
    /* A song with a pool plays from a runtime block of this instance's own,
     * which the ARM7 initializes. */
    uint32_t runtime = 0;
    if (flow->flags & AFX_FLAG_POOL) {
        runtime = afx_mem_alloc(AFX_SONG_RUNTIME_BYTES(flow->flags & AFX_FLAG_LANES), AFX_UPLOAD_ALIGN);
        if (!runtime) {
            afx_instance_slot_t rollback = { .required_channels = count, .map_addr = map_address,
                .map_arena = arena, .map_offset = offset };
            map_release(&rollback);
            g_available_channels |= channels;
            return -AFX_NO_AICA_RAM;
        }
    }
    plan->asset_index = asset_index;
    plan->index = index;
    plan->map_address = map_address;
    plan->bank_base = bank_base;
    plan->bank_bytes = bank_bytes;
    plan->runtime = runtime;
    plan->channels = channels;
    plan->count = count;
    plan->arena = arena;
    plan->offset = offset;
    plan->map_held = map_held;
    return AFX_OK;
}
static void activation_unreserve(const activation_plan_t *plan) {
    afx_instance_slot_t rollback = { .required_channels = plan->count, .map_addr = plan->map_address,
        .map_arena = plan->arena, .map_offset = plan->offset };
    map_release(&rollback);
    g_available_channels |= plan->channels;
    if (plan->runtime) (void)free_allocation(plan->runtime);
}
static int activation_send(const activation_plan_t *plan, afx_instance_t *out) {
    afx_asset_slot_t *flow = &g_assets[plan->asset_index];
    afx_instance_slot_t *slot = &g_instances[plan->index];
    if (!slot->generation) slot->generation = 1;
    afx_instance_t reference = AFX_MAKE_HANDLE(plan->index, slot->generation);
    afx_activation_t activation = {
        .image_base = flow->addr, .image_size = flow->size,
        .stream_offset = flow->stream_offset, .stream_size = flow->stream_size,
        .setups_offset = (flow->flags & AFX_FLAG_SONG) ? AFX_SONG_IMAGE_HEADER_BYTES : 0,
        .setup_count = flow->setup_count,
        .channel_map = plan->map_address, .required_channels = plan->count,
        .flags = flow->flags & (AFX_FLAG_CONTROLLED | AFX_FLAG_MUSIC | AFX_FLAG_MUSIC_CHORUS |
                                AFX_FLAG_LANES | AFX_FLAG_BANKS | AFX_FLAG_SONG | AFX_FLAG_POOL),
        .bank_base_units = (uint16_t)(plan->bank_base >> 5),
        .runtime_units = (uint16_t)(plan->runtime >> 5), .bank_bytes = plan->bank_bytes
    };
    uint32_t sequence = new_sequence(), start_tick = 0;
    int queued;
    /* A STOP or PAUSE that found the ring full was asked for before this. */
    if (g_endings_held) endings_send();
    uint32_t payload[AFX_CMD_PAYLOAD_WORDS];
    if (!afx_activation_pack(&activation, payload)) {
        queued = -AFX_BAD_BOUNDS;
    } else {
        /* ARM deadlines are absolute. A one-tick lead admits queue/G2 latency
         * while preserving the authored deltas instead of making later flows
         * catch up. The clock is read under the command's own lock. */
        g2_lock_scoped();
        start_tick = read_spu_word_raw(AFX_STATUS_ADDR + offsetof(afx_status_t, timer_ticks)) + 1u;
        afx_activation_set_start_tick(payload, start_tick);
        if (!plan->map_held)
            map_upload_locked(&plan->map, plan->map_address, plan->arena, plan->offset,
                              align_up(plan->count, AFX_CHANNEL_MAP_ALLOC_ALIGN));
        queued = queue_command_locked(AFX_CMD_ACTIVATE, reference, sequence, 0, payload, sizeof(payload));
    }
    if (queued) {
        activation_unreserve(plan);
        return queued;
    }
    slot->live = true;
    slot->pending = true;
    slot->asset_index = plan->asset_index;
    slot->map_addr = plan->map_address;
    slot->required_channels = plan->count;
    slot->map_arena = plan->arena;
    slot->map_offset = plan->offset;
    slot->channel_mask = plan->channels;
    slot->runtime_addr = plan->runtime;
    slot->start_tick = start_tick;
    slot->status = (afx_instance_status_t){ .reference = reference, .state = AFX_FREE,
                                             .sequence = sequence, .result = AFX_OK };
    ++flow->references;
    g_live_slots |= UINT64_C(1) << plan->index;
    *out = reference;
    return AFX_OK;
}
int afx_instance_activate(afx_asset_t asset, afx_instance_t *out) {
    HOST_GUARD(-AFX_BUSY);
    if (!out) return -AFX_INVALID_HANDLE;
    activation_plan_t plan;
    int result = activation_reserve(asset, &plan);
    return result ? result : activation_send(&plan, out);
}
static bool ended(const afx_instance_slot_t *slot) {
    return slot->recycling || slot->status.state == AFX_DONE || slot->status.state == AFX_ERROR;
}
/* Queues the STOP or PAUSE asked for, behind whatever is already queued for
 * the instance: the ARM7 takes commands in order. A queued STOP gives the
 * channels back at once, since any activation that takes them is queued after
 * it. The channel map stays reserved until RECYCLE: the ARM7 reads it until the
 * STOP. */
static int send_ending(uint32_t index) {
    afx_instance_slot_t *slot = &g_instances[index];
    uint32_t sequence = new_sequence();
    int queued = queue_command(slot->ending, AFX_MAKE_HANDLE(index, slot->generation),
                               sequence, 0, NULL, 0);
    if (queued) return queued;
    slot->ending_queued = true;
    slot->pending = true;
    slot->status.sequence = sequence;
    if (slot->ending == AFX_CMD_STOP) {
        g_available_channels |= slot->channel_mask;
        slot->channel_mask = 0;
    }
    return AFX_OK;
}
void endings_send(void) {
    for (uint32_t index = 0; g_endings_held && index < AFX_MAX_FLOW_SLOTS; ++index) {
        afx_instance_slot_t *slot = &g_instances[index];
        if (!slot->live || !slot->ending || slot->ending_queued) continue;
        /* One that ended meanwhile needs it no more; recycling releases it. */
        if (ended(slot)) slot->ending = 0;
        else if (send_ending(index)) return; /* Still full. */
        --g_endings_held;
    }
}
static int lifecycle(afx_instance_t instance, uint32_t opcode) {
    uint32_t index;
    if (!resolve_instance(instance, &index)) return -AFX_STALE_GENERATION;
    afx_instance_slot_t *slot = &g_instances[index];
    /* Asking again queues nothing, so a program may repeat STOP until the
     * instance is gone. A STOP may follow a PAUSE; nothing follows a STOP. */
    if (opcode == AFX_CMD_STOP && ended(slot)) return AFX_OK;
    if (slot->ending == AFX_CMD_STOP) return opcode == AFX_CMD_STOP ? AFX_OK : -AFX_BUSY;
    if (slot->ending == opcode) return AFX_OK;
    uint8_t previous = slot->ending;
    bool previous_queued = slot->ending_queued;
    slot->ending = (uint8_t)opcode;
    if (previous && !previous_queued) return AFX_OK; /* Held back already; it goes as this. */
    slot->ending_queued = false;
    if (g_endings_held) endings_send();
    int result = send_ending(index);
    if (result == -AFX_IPC_FULL) {
        ++g_endings_held; /* Sent with the next event, or before the next command. */
        return AFX_OK;
    }
    if (result) {
        slot->ending = previous;
        slot->ending_queued = previous_queued;
    }
    return result;
}
int afx_instance_stop(afx_instance_t instance) {
    HOST_GUARD(-AFX_BUSY); return lifecycle(instance, AFX_CMD_STOP); }
int afx_instance_pause(afx_instance_t instance) {
    HOST_GUARD(-AFX_BUSY); return lifecycle(instance, AFX_CMD_PAUSE); }
int afx_instance_replace(afx_instance_t old, afx_asset_t flow, afx_instance_t *out) {
    HOST_GUARD(-AFX_BUSY);
    if (!out) return -AFX_INVALID_HANDLE;
    uint32_t index;
    afx_instance_slot_t *slot = resolve_instance(old, &index) ? &g_instances[index] : NULL;
    activation_plan_t plan;
    /* An old instance that is gone, has ended or is stopping holds no channels. */
    if (!slot || ended(slot) || (slot->ending == AFX_CMD_STOP && slot->ending_queued)) {
        int result = activation_reserve(flow, &plan);
        return result ? result : activation_send(&plan, out);
    }
    /* Check everything before the STOP, so that a refusal leaves old playing. */
    if (g_endings_held) endings_send();
    if (!queue_has_room(2)) return -AFX_IPC_FULL;
    uint64_t channels = slot->channel_mask;
    g_available_channels |= channels;
    int result = activation_reserve(flow, &plan);
    if (result) {
        g_available_channels &= ~channels;
        return result;
    }
    /* With room, nothing is held back: old's ending is none or a queued PAUSE. */
    uint8_t previous = slot->ending;
    slot->ending = AFX_CMD_STOP;
    slot->ending_queued = false;
    slot->channel_mask = 0;
    result = send_ending(index);
    if (result) {
        activation_unreserve(&plan);
        g_available_channels &= ~channels;
        slot->channel_mask = channels;
        slot->ending = previous;
        slot->ending_queued = previous != 0;
        return result;
    }
    return activation_send(&plan, out);
}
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
int afx_instance_patch(afx_instance_t instance, uint8_t local_channel,
                       uint32_t mask, const uint16_t *values) {
    HOST_GUARD(-AFX_BUSY);
    uint32_t index;
    if (!resolve_instance(instance, &index)) return -AFX_STALE_GENERATION;
    if (g_instances[index].pending && g_instances[index].status.state != AFX_FREE)
        return -AFX_BUSY;
    if (local_channel >= g_instances[index].required_channels || (mask & ~AFX_PATCH_FIELD_MASK))
        return -AFX_BAD_COMMAND;
    uint32_t count = afx_field_value_bytes(mask) / 2u;
    if (count && !values) return -AFX_BAD_BOUNDS;
    /* One field goes in the command's second word, in place of a sequence. */
    if (count == 1)
        return enqueue(AFX_CMD_PATCH, instance,
                       AFX_PATCH_SINGLE_WORD(local_channel, afx_lowest_slot(mask), values[0]),
                       AFX_PATCH_SINGLE, NULL, 0);
    /* A PATCH carries AFX_PATCH_VALUES values: more go as a second, for the
     * fields after the first's. */
    uint32_t first = mask;
    if (count > AFX_PATCH_VALUES) {
        if (!queue_has_room(2)) return -AFX_IPC_FULL;
        first = 0;
        for (uint32_t bits = mask, taken = 0; taken < AFX_PATCH_VALUES; ++taken) {
            first |= bits & -bits;
            bits &= bits - 1u;
        }
    }
    afx_patch_payload_t patch = { .target = AFX_PATCH_TARGET(local_channel, first) };
    uint32_t taken = count < AFX_PATCH_VALUES ? count : AFX_PATCH_VALUES;
    for (uint32_t i = 0; i < taken; ++i) patch.values[i] = values[i];
    int result = enqueue(AFX_CMD_PATCH, instance, new_sequence(), 0, &patch, AFX_PATCH_BYTES(taken));
    if (result || first == mask) return result;
    patch = (afx_patch_payload_t){ .target = AFX_PATCH_TARGET(local_channel, mask & ~first) };
    for (uint32_t i = taken; i < count; ++i) patch.values[i - taken] = values[i];
    return enqueue(AFX_CMD_PATCH, instance, new_sequence(), 0, &patch, AFX_PATCH_BYTES(count - taken));
}
int afx_instance_gain(afx_instance_t instance, uint8_t gain) {
    HOST_GUARD(-AFX_BUSY);
    uint32_t index;
    if (!resolve_instance(instance, &index)) return -AFX_STALE_GENERATION;
    if (g_instances[index].pending && g_instances[index].status.state != AFX_FREE)
        return -AFX_BUSY;
    /* The gain is where other commands have a sequence: this reports nothing. */
    return enqueue(AFX_CMD_INSTANCE_GAIN, instance, gain, 0, NULL, 0);
}
int afx_instance_tempo(afx_instance_t instance, uint16_t scale_q8_8) {
    HOST_GUARD(-AFX_BUSY);
    uint32_t index;
    if (!resolve_instance(instance, &index)) return -AFX_STALE_GENERATION;
    if (g_instances[index].pending && g_instances[index].status.state != AFX_FREE)
        return -AFX_BUSY;
    if (scale_q8_8 < 16u || scale_q8_8 > 4096u) return -AFX_BAD_COMMAND;
    /* The period, in ticks per authored tick, is where other commands have
     * a sequence: this reports nothing. */
    return enqueue(AFX_CMD_INSTANCE_TEMPO, instance, (65536u + scale_q8_8 / 2u) / scale_q8_8, 0, NULL, 0);
}
int afx_instance_lanes_set(afx_instance_t instance, uint32_t modifier,
                           uint8_t first_lane, uint32_t mask, const uint8_t values[32]) {
    HOST_GUARD(-AFX_BUSY);
    uint32_t index;
    if (!resolve_instance(instance, &index)) return -AFX_STALE_GENERATION;
    const afx_instance_slot_t *slot = &g_instances[index];
    const afx_asset_slot_t *flow = &g_assets[slot->asset_index];
    if (slot->pending && slot->status.state != AFX_FREE) return -AFX_BUSY;
    if (!(flow->flags & AFX_FLAG_LANES) || modifier >= AFX_LANE_MODIFIER_COUNT ||
        first_lane > AFX_MAX_FLOW_CHANNELS - 32u || !mask || !values) return -AFX_BAD_COMMAND;
    /* A LANE_SET carries AFX_LANE_SPAN lanes: the 32 go as up to two. */
    uint32_t parts = !!(mask & 0xffffu) + !!(mask >> AFX_LANE_SPAN);
    if (parts > 1 && !queue_has_room(parts)) return -AFX_IPC_FULL;
    int result = AFX_OK;
    for (uint32_t half = 0; half < 2 && !result; ++half) {
        uint32_t bits = (mask >> (half * AFX_LANE_SPAN)) & 0xffffu;
        if (!bits) continue;
        afx_lane_payload_t request = { .first_lane = first_lane + half * AFX_LANE_SPAN, .mask = bits };
        memcpy(request.values, values + half * AFX_LANE_SPAN, sizeof(request.values));
        /* The values as far as the mask's last lane. */
        uint32_t last = 0;
        for (uint32_t left = bits >> 1; left; left >>= 1) ++last;
        result = enqueue(AFX_CMD_LANE_SET, instance, new_sequence(), modifier, &request,
                         offsetof(afx_lane_payload_t, values) + last + 1u);
    }
    return result;
}
/* Instances released since the end callback last ran, with their last status. */
static struct ended_instance { afx_instance_t instance; afx_instance_status_t status; } g_ended[AFX_MAX_FLOW_SLOTS];
static uint32_t g_ended_count;
static afx_end_callback_t g_end_callback;
static void *g_end_user;
/* Instances that looped since the loop callback last ran, with the status
 * the loop was reported with. One entry per instance: the last loop seen. */
static struct ended_instance g_looped[AFX_MAX_FLOW_SLOTS];
static uint32_t g_looped_count;
static afx_loop_callback_t g_loop_callback;
static void *g_loop_user;
void afx_set_end_callback(afx_end_callback_t callback, void *user) {
    mutex_lock(&g_host_mutex);
    g_end_callback = callback;
    g_end_user = user;
    mutex_unlock(&g_host_mutex);
}
void afx_set_loop_callback(afx_loop_callback_t callback, void *user) {
    mutex_lock(&g_host_mutex);
    g_loop_callback = callback;
    g_loop_user = user;
    mutex_unlock(&g_host_mutex);
}
static void note_looped(afx_instance_t instance, const afx_instance_status_t *status) {
    for (uint32_t i = 0; i < g_looped_count; ++i)
        if (g_looped[i].instance == instance) { g_looped[i].status = *status; return; }
    if (g_looped_count < AFX_MAX_FLOW_SLOTS)
        g_looped[g_looped_count++] = (struct ended_instance){ instance, *status };
}
void events_report_ended(void) {
    struct ended_instance ended[AFX_MAX_FLOW_SLOTS], looped[AFX_MAX_FLOW_SLOTS];
    mutex_lock(&g_host_mutex);
    uint32_t count = g_ended_count, loops = g_looped_count;
    afx_end_callback_t callback = g_end_callback;
    afx_loop_callback_t loop_callback = g_loop_callback;
    void *user = g_end_user, *loop_user = g_loop_user;
    memcpy(ended, g_ended, count * sizeof(ended[0]));
    memcpy(looped, g_looped, loops * sizeof(looped[0]));
    g_ended_count = g_looped_count = 0;
    mutex_unlock(&g_host_mutex);
    /* Unlocked, so the callback can start the next sound. */
    for (uint32_t i = 0; loop_callback && i < loops; ++i)
        loop_callback(looped[i].instance, &looped[i].status, loop_user);
    for (uint32_t i = 0; callback && i < count; ++i) callback(ended[i].instance, &ended[i].status, user);
}
/* An instance that ended is recycled, so its slot and channels come back
 * without the program asking. */
static void recycle_ended(uint32_t index) {
    afx_instance_slot_t *slot = &g_instances[index];
    if (slot->pending || slot->recycling || slot->recycle_refused ||
        (slot->status.state != AFX_DONE && slot->status.state != AFX_ERROR)) return;
    afx_instance_status_t last = slot->status;
    uint32_t sequence = new_sequence();
    slot->recycle_wanted = enqueue(AFX_CMD_RECYCLE, last.reference, sequence, 0, NULL, 0) != AFX_OK;
    if (slot->recycle_wanted) {
        g_recycles_held |= UINT64_C(1) << index;
        return; /* Retried with the next event. */
    }
    g_recycles_held &= ~(UINT64_C(1) << index);
    slot->pending = slot->recycling = true;
    slot->ended = last;
    slot->status.sequence = sequence;
}
static bool take_slot(uint32_t index, bool whole) {
    afx_instance_slot_t *slot = &g_instances[index];
    afx_instance_status_t observed = slot->status;
    if (!read_observed(index, &slot->observed_epoch, &observed, whole)) {
        if (slot->recycle_wanted) recycle_ended(index);
        return false;
    }
    afx_instance_t reference = AFX_MAKE_HANDLE(index, slot->generation);
    /* FREE carries no generation in its reference, so its sequence is the
     * guard against a delayed recycle observation freeing this slot after
     * it has been reused by a later generation. */
    if (slot->recycling && observed.reference == 0 && observed.state == AFX_FREE &&
        observed.sequence == slot->status.sequence) {
        if (g_ended_count < AFX_MAX_FLOW_SLOTS)
            g_ended[g_ended_count++] = (struct ended_instance){ reference, slot->ended };
        release_instance_preserving_generation(index);
        return true;
    }
    if (observed.reference != reference || !observed.sequence ||
        observed.sequence < slot->status.sequence) return true;
    uint32_t expected = slot->status.sequence;
    if (slot->recycling) {
        /* Refused (it was not over after all): keep the slot, stop asking. */
        if (observed.sequence >= expected) {
            slot->recycling = slot->pending = false;
            slot->recycle_refused = true;
            slot->status = observed;
        }
        return true;
    }
    /* A terminal record carries no loop count: keep the last one reported. */
    if (observed.state == AFX_DONE || observed.state == AFX_ERROR) observed.loops = slot->status.loops;
    else if (observed.loops != slot->status.loops && slot->status.state != AFX_FREE)
        note_looped(reference, &observed);
    if (memcmp(&observed, &slot->status, sizeof(observed)))
        slot->status = observed;
    if (slot->pending && observed.sequence >= expected)
        {
            if (slot->staging_addr) {
                (void)free_allocation(slot->staging_addr);
                slot->staging_addr = 0;
            }
            slot->pending = false;
            if (slot->ending_queued) {
                slot->ending = 0;
                slot->ending_queued = false;
            }
        }
    /* The ARM7 keeps no context for an instance that ended, so its channels
     * can go to the next activation before RECYCLE comes back. */
    if (observed.state == AFX_DONE || observed.state == AFX_ERROR) {
        g_available_channels |= slot->channel_mask;
        slot->channel_mask = 0;
    }
    recycle_ended(index);
    return true;
}
bool update_slot(uint32_t index) { return take_slot(index, false); }
int afx_instance_refresh(afx_instance_t instance) {
    HOST_GUARD(-AFX_BUSY);
    uint32_t index;
    if (!g_ready || !g_lifecycle) return -AFX_UNSUPPORTED;
    if (!resolve_instance(instance, &index)) return -AFX_STALE_GENERATION;
    /* An odd epoch never matches a stable one, so the record is read even if
     * it was read before; a publication in progress is retried. */
    for (uint32_t attempt = 0; attempt < 4; ++attempt) {
        g_instances[index].observed_epoch = 1u;
        if (take_slot(index, true)) break;
    }
    return AFX_OK;
}
int afx_instance_status(afx_instance_t instance, afx_instance_status_t *out) {
    HOST_GUARD(-AFX_BUSY);
    uint32_t index;
    if (!out || !resolve_instance(instance, &index)) return -AFX_STALE_GENERATION;
    *out = g_instances[index].status;
    return AFX_OK;
}
uint32_t afx_instance_start_tick(afx_instance_t instance) {
    HOST_GUARD(0);
    uint32_t index;
    return resolve_instance(instance, &index) ? g_instances[index].start_tick : 0;
}
