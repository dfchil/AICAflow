/* Streamed audio: one ring of sample data per channel in a bank of its own,
 * played by a flow built here that loops over the rings. See
 * docs/design/stream-channel.md. */
#include "host_internal.h"

#include <aicaflow/stream.h>

enum {
    STREAM_BLOCK = AFX_UPLOAD_ALIGN, /* G2 DMA moves whole 32-byte blocks. */
    STREAM_DEFAULT_FRAMES = 16384,
    STREAM_MIN_FRAMES = 1024,
    STREAM_TICK_SAMPLES = 256 - AFX_TIMER_RELOAD, /* Output samples in one firmware timer tick. */
    /* Only data played this many ticks ago is overwritten. The executor keys
     * the voices on in its pass for the start tick, some time after it: on a
     * console the voice's own position was up to a tick behind what one tick
     * here allows for, and new data reached it before it was played. In PCM
     * that is a click; an ADPCM voice stays at a wrong level from there on. */
    STREAM_LATE_TICKS = 4,
    /* After an underrun, writing resumes this many ticks ahead of the play position. */
    STREAM_LEAD_TICKS = 4,
    STREAM_BANK_ID = 0x4d525453u, /* "STRM" */
    STREAM_FLOW_BYTES = 512,
    /* A clock worked out from an earlier reading may be this many ticks
     * behind the firmware's; see clock_ticks(). */
    STREAM_CLOCK_AHEAD = 4,
    /* The host's timer is checked against readings at least this far apart. */
    STREAM_CLOCK_PROVE_MS = 256
};

/* How long a stream works the firmware's clock out from its last reading
 * over G2 and the host's millisecond timer, in milliseconds; 0 reads the
 * clock in every call. The host's timer must then count the console's real
 * milliseconds, as KOS's does. A host that builds the library on the shim
 * headers says so with AFX_HOST_STREAM_CLOCK_MS (platform_shim.h). */
#ifdef AFX_HOST_STREAM_CLOCK_MS
#define STREAM_CLOCK_MS AFX_HOST_STREAM_CLOCK_MS
#else
#define STREAM_CLOCK_MS 64u
#endif

typedef struct {
    const void *source;
    uint32_t address; /* Absolute AICA byte address. */
    uint32_t bytes;
} stream_transfer_t;

struct afx_stream {
    bool open;
    uint8_t format, channels, gain;
    uint8_t pan[AFX_STREAM_MAX_CHANNELS];
    uint32_t ring_bytes; /* One channel's ring. */
    uint32_t ring_addr; /* Absolute AICA byte address of channel 0's ring. */
    uint32_t pitch_mul, pitch_shift; /* Frames = output samples * mul >> shift. */
    afx_bank_t bank;
    afx_asset_t flow;
    afx_instance_t instance;
    uint8_t *stage[AFX_STREAM_MAX_CHANNELS]; /* ring_bytes each, 32-byte aligned. */
    /* Bytes per channel. A batch in transfer stays staged until it is done. */
    uint32_t staged;
    uint64_t committed; /* In the ring since the start. */
    uint32_t tick_seen; /* Timer tick of the last look at the clock. */
    /* The firmware's clock as last read over G2, and the host's millisecond
     * then; known while later looks may be worked out from them. The anchor
     * is an earlier reading, which the host's timer is checked against. */
    bool clock_known, clock_anchored;
    uint32_t clock_ticks, clock_ms, anchor_ticks, anchor_ms;
    uint64_t ticks; /* Timer ticks since the start tick. */
    bool reached; /* The start tick has come. */
    bool starved;
    uint32_t underruns;
    /* Set while a call works on the stream, so a transfer's interrupt leaves it alone. */
    volatile bool in_call;
    volatile uint32_t batch_bytes; /* Bytes per channel in transfer; zero for none. */
    volatile uint32_t transfer_index;
    volatile bool batch_done, batch_stalled;
    /* The batch in transfer reads the caller's data, not the stage. */
    bool batch_lent;
    uint32_t transfer_count;
    stream_transfer_t transfers[2u * AFX_STREAM_MAX_CHANNELS];
};

static struct afx_stream g_streams[AFX_STREAM_MAX_OPEN];
static void stream_dma_complete(void *data);
static void stream_dma_kick(void);

static bool valid(const afx_stream_t *s) {
    return s >= g_streams && s < g_streams + AFX_STREAM_MAX_OPEN && s->open;
}

static uint32_t frames_to_bytes(const afx_stream_t *s, uint64_t frames) {
    return (uint32_t)(s->format == AFX_STREAM_ADPCM ? frames / 2u : frames * 2u);
}
static uint64_t bytes_to_frames(const afx_stream_t *s, uint64_t bytes) {
    return s->format == AFX_STREAM_ADPCM ? bytes * 2u : bytes / 2u;
}

/* UI pan 0..31 as the AICA's: bit 4 selects left, the low bits attenuate the
 * other side. */
static uint16_t direct_word(uint8_t pan) {
    return (uint16_t)(0x0f00u | (pan < 16 ? 0x10u | (15u - pan) : pan - 16u));
}

/* The AICA pitch word nearest to rate, and the same ratio for the play position.
 * scaled stays below 2 * 88200 for rates up to 88200, so scaled * 1024 fits
 * 32 bits and the division is a 32-bit one. */
static uint16_t pitch_word(afx_stream_t *s, uint32_t rate) {
    int octave = 1;
    while (octave > -7 && (octave >= 0 ? 44100u << octave : 44100u >> -octave) > rate) --octave;
    uint32_t scaled = octave >= 0 ? rate : rate << -octave;
    uint32_t base = octave >= 0 ? 44100u << octave : 44100u;
    uint32_t fns = (scaled * 1024u + base / 2u) / base - 1024u;
    if (fns >= 1024u) { ++octave; fns = 0; }
    s->pitch_mul = octave >= 0 ? (1024u + fns) << octave : 1024u + fns;
    s->pitch_shift = octave >= 0 ? 10u : 10u + (uint32_t)-octave;
    return (uint16_t)((((uint32_t)octave & 0xfu) << 11) | fns);
}

/* committed % ring_bytes without a 64-bit division, which the SH-4 does in a
 * library routine of half a kilobyte. ring_bytes is below 2^17, so a
 * remainder shifted left by 15 fits 32 bits: the count goes in 15 bits at a
 * time. */
static uint32_t ring_offset(const afx_stream_t *s) {
    uint32_t r = (uint32_t)(s->committed >> 45) % s->ring_bytes;
    for (int shift = 30; shift >= 0; shift -= 15)
        r = ((r << 15) | ((uint32_t)(s->committed >> shift) & 0x7fffu)) % s->ring_bytes;
    return r;
}

/* The firmware's timer tick, looked at once in a call: the library's calls
 * are short against a tick. ticks is a tick the clock has reached, and the
 * clock is at most ahead ticks past it, before the tick a snapshot may be
 * old by.
 *
 * A reading over G2 is the clock itself, and costs more than the rest of a
 * call. For STREAM_CLOCK_MS after one, a stream works the clock out from the
 * host's millisecond timer instead. A tick is 44 samples, 0.9977 ms. When the
 * timer is e ms on, more than e - 1 ms and less than e + 1 ms have passed, so
 * the clock has gained e - 1 to e + 2 ticks; the stream takes e - 2, which
 * holds for a timer up to 1.3 % off as well, and is then at most four behind.
 * An older tick only makes the room to write smaller, the played count lower
 * and an underrun seen a little sooner.
 *
 * The timer is not taken on trust: an overclocked console's runs fast, and
 * an emulator's may not follow its AICA. Every reading is checked against
 * the timer's count since the stream's anchor, an earlier reading a quarter
 * of a second or more before it. The streams work the clock out only once a
 * reading has agreed; when one disagrees, it is the new anchor, and every
 * stream reads the clock in each call until one agrees again. A reading that
 * the millisecond changed under is used once and neither kept nor checked. */
typedef struct {
    bool read;
    uint32_t ticks, ahead;
} stream_clock_t;

#if STREAM_CLOCK_MS
/* The host's timer has agreed with the firmware's clock, and not disagreed since. */
static volatile bool g_clock_proved;

/* Checks a reading against the timer's count since the anchor: the ticks
 * gained are the milliseconds and 0.23 % more, to within the two ticks that
 * a millisecond's and a snapshot's edges move it, one more for a busy
 * firmware, and 0.8 %. Too soon after the anchor it tells nothing. */
static void clock_prove(afx_stream_t *s, uint32_t ticks, uint32_t now) {
    uint32_t ms = now - s->anchor_ms;
    if (s->clock_anchored && ms < STREAM_CLOCK_PROVE_MS) return;
    int32_t off = (int32_t)(ticks - s->anchor_ticks - ms - (ms >> 9));
    int32_t margin = 3 + (int32_t)(ms >> 7);
    /* A stream that was idle for long starts again from this reading. */
    bool old = ms >= (1u << 20);
    if (s->clock_anchored && !old) g_clock_proved = off >= -margin && off <= margin;
    /* A new anchor where there is none, it disagrees or it is old, so that
     * the counts stay small. */
    if (!s->clock_anchored || !g_clock_proved || ms >= (1u << 19)) {
        s->clock_anchored = true;
        s->anchor_ticks = ticks;
        s->anchor_ms = now;
    }
}
#endif

static uint32_t clock_ticks(afx_stream_t *s, stream_clock_t *clock) {
    if (clock->read) return clock->ticks;
    clock->read = true;
#if STREAM_CLOCK_MS
    uint32_t now = (uint32_t)timer_ms_gettime64(), passed = now - s->clock_ms;
    if (s->clock_known && g_clock_proved && passed < STREAM_CLOCK_MS) {
        clock->ticks = s->clock_ticks + (passed > 2u ? passed - 2u : 0);
        clock->ahead = STREAM_CLOCK_AHEAD;
        return clock->ticks;
    }
    clock->ticks = afx_status_timer_ticks();
    s->clock_known = (uint32_t)timer_ms_gettime64() == now;
    if (s->clock_known) clock_prove(s, clock->ticks, now);
    s->clock_ticks = clock->ticks;
    s->clock_ms = now;
#else
    (void)s;
    clock->ticks = afx_status_timer_ticks();
#endif
    return clock->ticks;
}

/* Bytes of each ring surely played (low) and possibly played (high). */
static void play_bounds(afx_stream_t *s, stream_clock_t *clock, uint64_t *low, uint64_t *high) {
    *low = *high = 0;
    if (!s->instance) return;
    int32_t delta = (int32_t)(clock_ticks(s, clock) - s->tick_seen);
    if (delta >= 0) {
        s->reached = true;
        s->ticks += (uint32_t)delta;
        s->tick_seen += (uint32_t)delta;
    }
    /* Ticks since the start tick that have surely come, and that may have:
     * a clock that is behind may have reached the start tick already. */
    uint64_t sure = 0, may;
    if (s->reached) {
        if (s->ticks > STREAM_LATE_TICKS) sure = s->ticks - STREAM_LATE_TICKS;
        may = s->ticks + 1u + clock->ahead;
    } else {
        int32_t past = delta + 1 + (int32_t)clock->ahead;
        if (past <= 0) return;
        may = (uint32_t)past;
    }
    uint64_t low_frames = (sure * STREAM_TICK_SAMPLES * s->pitch_mul) >> s->pitch_shift;
    uint64_t high_frames = ((may * STREAM_TICK_SAMPLES * s->pitch_mul) >> s->pitch_shift) + 1u;
    if (s->format == AFX_STREAM_ADPCM) {
        *low = low_frames / 2u;
        *high = (high_frames + 1u) / 2u;
    } else {
        *low = low_frames * 2u;
        *high = high_frames * 2u;
    }
}

static int transfer_start(afx_stream_t *s) {
    const stream_transfer_t *t = &s->transfers[s->transfer_index];
    /* A lent batch's data was written back once, when it was planned. */
    if (!s->batch_lent) dcache_wback_range((uintptr_t)t->source, t->bytes);
    return spu_dma_transfer((void *)t->source, t->address, t->bytes, 0, stream_dma_complete, s);
}

/* A transfer's end: an interrupt on the console, inside spu_dma_transfer() on
 * a PC. The channel is free again here, so the batch's next transfer starts,
 * or after the batch's last, another stream's batch the channel refused. */
static void stream_dma_complete(void *data) {
    afx_stream_t *s = data;
    if (++s->transfer_index < s->transfer_count) {
        if (transfer_start(s)) s->batch_stalled = true;
        return;
    }
    s->batch_done = true;
    stream_dma_kick();
}

static bool stream_dma_active(void) {
    for (uint32_t i = 0; i < AFX_STREAM_MAX_OPEN; ++i)
        if (g_streams[i].batch_bytes && !g_streams[i].batch_done && !g_streams[i].batch_stalled)
            return true;
    return false;
}

/* Takes a finished batch out of the staging buffers. */
static void batch_finish(afx_stream_t *s) {
    uint32_t bytes = s->batch_bytes;
    if (!bytes) return;
    if (s->batch_stalled) {
        s->batch_stalled = false;
        if (transfer_start(s)) s->batch_stalled = true;
    }
    if (!s->batch_done) return;
    if (!s->batch_lent) {
        for (uint32_t c = 0; c < s->channels; ++c)
            memmove(s->stage[c], s->stage[c] + bytes, s->staged - bytes);
        s->staged -= bytes;
    }
    s->batch_lent = false;
    s->committed += bytes;
    s->starved = false;
    s->batch_done = false;
    s->batch_bytes = 0;
}

/* Starts moving the whole blocks of up to have bytes per channel from
 * source[] that the ring has room for, and returns the bytes moving. */
static uint32_t batch_from(afx_stream_t *s, stream_clock_t *clock, const uint8_t *const source[], uint32_t have, bool lent) {
    uint64_t low, high;
    play_bounds(s, clock, &low, &high);
    if (high > s->committed) {
        /* Playing may have passed the written data: resume ahead of it. */
        uint64_t lead = ((uint64_t)STREAM_LEAD_TICKS * STREAM_TICK_SAMPLES * s->pitch_mul) >> s->pitch_shift;
        if (!s->starved) { s->starved = true; ++s->underruns; }
        s->committed = (high + frames_to_bytes(s, lead) + STREAM_BLOCK - 1u) & ~(uint64_t)(STREAM_BLOCK - 1u);
    }
    uint64_t unplayed = s->committed - (low < s->committed ? low : s->committed);
    uint32_t room = unplayed < s->ring_bytes ? s->ring_bytes - (uint32_t)unplayed : 0;
    uint32_t bytes = have < room ? have : room;
    bytes &= ~(STREAM_BLOCK - 1u);
    if (!bytes) return 0;
    uint32_t offset = ring_offset(s);
    uint32_t first = bytes < s->ring_bytes - offset ? bytes : s->ring_bytes - offset;
    uint32_t count = 0;
    for (uint32_t c = 0; c < s->channels; ++c) {
        uint32_t ring = s->ring_addr + c * s->ring_bytes;
        s->transfers[count++] = (stream_transfer_t){ source[c], ring + offset, first };
        if (bytes > first)
            s->transfers[count++] = (stream_transfer_t){ source[c] + first, ring, bytes - first };
    }
    s->transfer_count = count;
    s->transfer_index = 0;
    s->batch_done = s->batch_stalled = false;
    s->batch_lent = lent;
    s->batch_bytes = bytes;
    if (lent)
        for (uint32_t i = 0; i < count; ++i)
            dcache_wback_range((uintptr_t)s->transfers[i].source, s->transfers[i].bytes);
    /* The channel may be taken, by an upload or another stream. Staged data
     * stays staged, and a batch of it is planned again later; a lent batch
     * waits as it is, stalled, and starts when the transfer on the channel
     * ends (stream_dma_kick) or at the stream's next call. */
    if (transfer_start(s)) {
        if (lent) s->batch_stalled = true;
        else s->batch_bytes = 0;
    }
    return s->batch_bytes;
}

/* Starts moving the staged whole blocks the ring has room for. */
static void batch_start(afx_stream_t *s, stream_clock_t *clock) {
    if (s->batch_bytes) return;
    (void)batch_from(s, clock, (const uint8_t *const *)s->stage, s->staged, false);
}

/* Bytes per channel written but not in the ring yet. */
static uint32_t pending_bytes(const afx_stream_t *s) {
    return s->staged + (s->batch_lent ? s->batch_bytes : 0u);
}

static void service(afx_stream_t *s, stream_clock_t *clock) {
    batch_finish(s);
    batch_start(s, clock);
    batch_finish(s); /* A PC's transfer is done at once. */
}

/* An upload's transfer or a stream's batch ended: the channel is free, until
 * the upload's next transfer, which waits while a stream's batch runs. A
 * stalled batch goes on first, then staged data starts. A stream in a call
 * of its own moves its data on there. */
static void stream_dma_kick(void) {
    stream_clock_t clock = {0};
    for (uint32_t i = 0; i < AFX_STREAM_MAX_OPEN; ++i) {
        afx_stream_t *s = &g_streams[i];
        if (s->open && !s->in_call && s->batch_bytes && s->batch_stalled) {
            s->batch_stalled = false;
            if (transfer_start(s)) s->batch_stalled = true;
        }
    }
    for (uint32_t i = 0; i < AFX_STREAM_MAX_OPEN; ++i)
        if (g_streams[i].open && !g_streams[i].in_call) batch_start(&g_streams[i], &clock);
}

static void batch_wait(afx_stream_t *s) {
    while (s->batch_bytes && !s->batch_done) {
        if (s->batch_stalled) batch_finish(s);
        else thd_pass();
    }
    batch_finish(s);
}

static void stream_free(afx_stream_t *s) {
    for (uint32_t c = 0; c < AFX_STREAM_MAX_CHANNELS; ++c) free(s->stage[c]);
    memset(s, 0, sizeof(*s));
}

/* afx_init() and afx_shutdown() reset the allocator; the streams go with it. */
static void streams_reset(void) {
    for (uint32_t i = 0; i < AFX_STREAM_MAX_OPEN; ++i) stream_free(&g_streams[i]);
#if STREAM_CLOCK_MS
    g_clock_proved = false;
#endif
}

/* The rings: one silent bank that no file names. */
static int rings_reserve(afx_stream_t *s) {
    uint32_t index, bytes = s->ring_bytes * s->channels;
    HOST_GUARD(-AFX_BUSY);
    if (bytes > g_asset_limit) return -AFX_NO_AICA_RAM;
    afx_asset_t asset = reserve_asset(bytes, STREAM_BLOCK, true);
    if (!asset) return -AFX_NO_AICA_RAM;
    (void)resolve_asset(asset, &index);
    g_assets[index].sample_bank = true;
    s->ring_addr = g_assets[index].addr;
    spu_memset(s->ring_addr, 0, bytes);
    s->bank = (afx_bank_t){ .asset = asset, .id = { STREAM_BANK_ID, asset }, .bytes = bytes };
    return AFX_OK;
}

/* The flow: one looping note per channel in one tick, then PARK. */
static int flow_build(afx_stream_t *s, uint32_t ring_frames, uint16_t pitch) {
    uint8_t file[STREAM_FLOW_BYTES] = {0};
    uint32_t setups = s->channels * AFX_SETUP_BYTES;
    uint32_t image_at = align_up((uint32_t)sizeof(afx_file_header_t) + s->channels * 12u, AFX_UPLOAD_ALIGN);
    uint32_t stream_bytes = 0, written;
    uint8_t *image = file + image_at, *stream = image + setups;
    uint32_t capacity = STREAM_FLOW_BYTES - image_at - setups;
    for (uint32_t c = 0; c < s->channels; ++c) {
        uint32_t offset = c * s->ring_bytes;
        uint16_t fields[AFX_FIELD_COUNT] = {0};
        fields[AFX_FIELD_CONTROL] = (uint16_t)(0x0200u | (s->format == AFX_STREAM_ADPCM ? 0x0180u : 0) |
                                               (offset >> 16));
        fields[AFX_FIELD_SAMPLE_LOW] = (uint16_t)offset;
        fields[AFX_FIELD_LOOP_END] = (uint16_t)ring_frames;
        fields[AFX_FIELD_ENV_AD] = 0x001f;
        fields[AFX_FIELD_ENV_DR] = 0x001f;
        fields[AFX_FIELD_PITCH] = pitch;
        fields[AFX_FIELD_DIRECT] = direct_word(s->pan[c]);
        fields[AFX_FIELD_MIX] = 0x0024; /* No attenuation, filter off. */
        for (unsigned field = AFX_FIELD_FILTER_LEVEL0; field <= AFX_FIELD_FILTER_LEVEL4; ++field)
            fields[field] = 0x1fff;
        for (uint32_t field = 0; field < AFX_FIELD_COUNT; ++field)
            afx_write16(image + c * AFX_SETUP_BYTES + field * 2u, fields[field]);
        uint8_t *relocation = file + sizeof(afx_file_header_t) + c * 12u;
        afx_write32(relocation, c * AFX_SETUP_BYTES);
        afx_write32(relocation + 4, offset);
        afx_write32(relocation + 8, s->ring_bytes);
        afx_event_t note = { .opcode = AFX_OP_NOTE, .channel = (uint8_t)c, .setup = (uint16_t)c };
        if (afx_encode_event(stream + stream_bytes, capacity - stream_bytes, &note, NULL, &written))
            return -AFX_BAD_FORMAT;
        stream_bytes += written;
    }
    afx_event_t park = { .opcode = AFX_OP_PARK };
    if (afx_encode_event(stream + stream_bytes, capacity - stream_bytes, &park, NULL, &written))
        return -AFX_BAD_FORMAT;
    stream_bytes += written;
    uint32_t image_bytes = setups + stream_bytes, total = image_at + image_bytes;
    afx_file_header_t header = {
        .magic = AFX_FILE_MAGIC, .abi = AFX_FILE_VERSION, .total_size = total,
        .flags = AFX_FLAG_CONTROLLED, .image_offset = image_at, .image_size = image_bytes,
        .stream_offset = setups, .stream_size = stream_bytes,
        .control_id = afx_control_id(image, image_bytes), .setup_count = s->channels,
        .bank_id_low = s->bank.id.low, .bank_id_high = s->bank.id.high,
        .relocations_offset = sizeof(afx_file_header_t), .relocation_count = s->channels,
        .required_channels = s->channels, .tick_rate_num = 1000, .tick_rate_den = 1
    };
    afx_encode_header(file, &header);
    /* A library built without AFX_VALIDATE_ASSETS trusts the header's work profile. */
    afx_file_header_t checked;
    afx_validation_profile_t profile;
    if (afx_file_validate_profile(file, total, &checked, &profile)) return -AFX_BAD_FORMAT;
    header.work_profile = AFX_WORK_PROFILE(profile.peak_commands, profile.peak_register_writes);
    afx_encode_header(file, &header);
    return afx_bank_flow_upload(&s->bank, file, total, &s->flow);
}

int afx_stream_open(const afx_stream_config_t *config, afx_stream_t **out_stream) {
    if (!out_stream) return -AFX_BAD_BOUNDS;
    *out_stream = NULL;
    if (!config || !config->channels || config->channels > AFX_STREAM_MAX_CHANNELS ||
        config->rate_hz < 2000u || config->rate_hz > 88200u ||
        (config->format != AFX_STREAM_PCM16 && config->format != AFX_STREAM_ADPCM))
        return -AFX_BAD_BOUNDS;
    uint32_t ring_frames = config->ring_frames ? config->ring_frames : STREAM_DEFAULT_FRAMES;
    uint32_t block_frames = config->format == AFX_STREAM_ADPCM ? STREAM_BLOCK * 2u : STREAM_BLOCK / 2u;
    if (ring_frames < STREAM_MIN_FRAMES || ring_frames > UINT16_MAX || ring_frames % block_frames)
        return -AFX_BAD_BOUNDS;
    afx_stream_t *s = NULL;
    for (uint32_t i = 0; i < AFX_STREAM_MAX_OPEN && !s; ++i)
        if (!g_streams[i].open && !g_streams[i].in_call) s = &g_streams[i];
    if (!s) return -AFX_BUSY;
    /* The upload code reaches this module only through these, so a program
     * without streams does not link it. */
    g_stream_dma_active = stream_dma_active;
    g_stream_dma_kick = stream_dma_kick;
    g_streams_reset = streams_reset;
    memset(s, 0, sizeof(*s));
    s->in_call = true; /* Reserved, and out of stream_dma_kick()'s way until it is whole. */
    s->format = (uint8_t)config->format;
    s->channels = (uint8_t)config->channels;
    s->gain = 255;
    s->ring_bytes = frames_to_bytes(s, ring_frames);
    for (uint32_t c = 0; c < s->channels; ++c) s->pan[c] = s->channels == 2 ? (c ? 31 : 0) : 16;
    int result = AFX_OK;
    for (uint32_t c = 0; c < s->channels && !result; ++c)
        if (!(s->stage[c] = upload_image_alloc(s->ring_bytes))) result = -AFX_NO_HOST_RAM;
    if (!result) result = rings_reserve(s);
    if (!result) result = flow_build(s, ring_frames, pitch_word(s, config->rate_hz));
    if (result) {
        if (s->bank.asset) (void)afx_asset_free(s->bank.asset);
        stream_free(s);
        return result;
    }
    s->open = true;
    s->in_call = false;
    *out_stream = s;
    return AFX_OK;
}

int afx_stream_start(afx_stream_t *stream) {
    if (!valid(stream)) return -AFX_INVALID_HANDLE;
    if (stream->instance) return -AFX_BUSY;
    afx_instance_t instance;
    int result = afx_instance_activate(stream->flow, &instance);
    if (result) return result;
    stream->in_call = true;
    stream->tick_seen = afx_instance_start_tick(instance);
    stream->ticks = 0;
    stream->reached = false;
    stream->instance = instance;
    stream->in_call = false;
    if (stream->gain != 255) (void)afx_instance_gain(instance, stream->gain);
    return AFX_OK;
}

int afx_stream_stop(afx_stream_t *stream) {
    if (!valid(stream)) return -AFX_INVALID_HANDLE;
    stream->in_call = true;
    batch_wait(stream);
    if (stream->instance) (void)afx_instance_stop(stream->instance);
    stream->instance = 0;
    stream->reached = false;
    stream->ticks = 0;
    stream->staged = 0;
    stream->committed = 0;
    stream->starved = false;
    /* The ring keeps what it held: clearing it here cost the caller 11 ms
     * for 64 KB, and the next start plays only what is written after it. */
    stream->in_call = false;
    return AFX_OK;
}

int afx_stream_close(afx_stream_t *stream) {
    int result = afx_stream_stop(stream);
    if (result) return result;
    stream->in_call = true;
    stream->open = false;
    /* The flow goes when its instance has ended, and the bank with the flow. */
    (void)afx_asset_release(stream->flow);
    (void)afx_asset_release(stream->bank.asset);
    stream_free(stream);
    return AFX_OK;
}

static uint32_t space_bytes(afx_stream_t *s, stream_clock_t *clock) {
    uint64_t low, high;
    play_bounds(s, clock, &low, &high);
    uint64_t unplayed = s->committed + pending_bytes(s) - (low < s->committed ? low : s->committed);
    uint32_t room = unplayed < s->ring_bytes ? s->ring_bytes - (uint32_t)unplayed : 0;
    uint32_t stage = s->ring_bytes - s->staged;
    return room < stage ? room : stage;
}

uint32_t afx_stream_space(afx_stream_t *stream) {
    if (!valid(stream)) return 0;
    stream->in_call = true;
    stream_clock_t clock = {0};
    uint32_t frames = (uint32_t)bytes_to_frames(stream, space_bytes(stream, &clock));
    stream->in_call = false;
    return frames;
}

int afx_stream_write(afx_stream_t *stream, const void *const channel_data[], uint32_t frames) {
    if (!valid(stream)) return -AFX_INVALID_HANDLE;
    if (!channel_data) return -AFX_BAD_BOUNDS;
    for (uint32_t c = 0; c < stream->channels; ++c)
        if (!channel_data[c]) return -AFX_BAD_BOUNDS;
    stream->in_call = true;
    batch_finish(stream);
    stream_clock_t clock = {0};
    uint32_t space = (uint32_t)bytes_to_frames(stream, space_bytes(stream, &clock));
    if (frames > space) frames = space;
    if (stream->format == AFX_STREAM_ADPCM) frames &= ~1u;
    uint32_t bytes = frames_to_bytes(stream, frames);
    for (uint32_t c = 0; c < stream->channels; ++c)
        memcpy(stream->stage[c] + stream->staged, channel_data[c], bytes);
    stream->staged += bytes;
    service(stream, &clock);
    stream->in_call = false;
    return (int)frames;
}

int afx_stream_write_lent(afx_stream_t *stream, const void *const channel_data[], uint32_t frames) {
    if (!valid(stream)) return -AFX_INVALID_HANDLE;
    if (!channel_data) return -AFX_BAD_BOUNDS;
    uint32_t misaligned = 0;
    for (uint32_t c = 0; c < stream->channels; ++c) {
        if (!channel_data[c]) return -AFX_BAD_BOUNDS;
        misaligned |= (uint32_t)(uintptr_t)channel_data[c];
    }
    stream->in_call = true;
    batch_finish(stream);
    stream_clock_t clock = {0};
    uint32_t space = (uint32_t)bytes_to_frames(stream, space_bytes(stream, &clock));
    if (frames > space) frames = space;
    if (stream->format == AFX_STREAM_ADPCM) frames &= ~1u;
    uint32_t bytes = frames_to_bytes(stream, frames);
    uint32_t lent = 0;
    /* Whole blocks go to the ring from the caller's data when nothing
     * written before is waiting; the rest is copied as afx_stream_write's. */
    if (!stream->staged && !stream->batch_bytes && !(misaligned & (STREAM_BLOCK - 1u)))
        lent = batch_from(stream, &clock, (const uint8_t *const *)channel_data, bytes, true);
    if (bytes > lent) {
        for (uint32_t c = 0; c < stream->channels; ++c)
            memcpy(stream->stage[c] + stream->staged, (const uint8_t *)channel_data[c] + lent, bytes - lent);
        stream->staged += bytes - lent;
    }
    service(stream, &clock);
    stream->in_call = false;
    return (int)frames;
}

int afx_stream_lending(afx_stream_t *stream) {
    return valid(stream) && stream->batch_lent && stream->batch_bytes && !stream->batch_done;
}

int afx_stream_poll(afx_stream_t *stream) {
    if (!valid(stream)) return -AFX_INVALID_HANDLE;
    stream->in_call = true;
    stream_clock_t clock = {0};
    service(stream, &clock);
    int pending = pending_bytes(stream) != 0;
    stream->in_call = false;
    return pending;
}

int afx_stream_flush(afx_stream_t *stream) {
    if (!valid(stream)) return -AFX_INVALID_HANDLE;
    stream->in_call = true;
    batch_finish(stream);
    uint32_t pad = (uint32_t)-stream->staged & (STREAM_BLOCK - 1u);
    for (uint32_t c = 0; c < stream->channels && pad; ++c)
        memset(stream->stage[c] + stream->staged, 0, pad);
    stream->staged += pad;
    stream_clock_t clock = {0};
    service(stream, &clock);
    stream->in_call = false;
    return AFX_OK;
}

uint64_t afx_stream_played(afx_stream_t *stream) {
    uint64_t low, high;
    if (!valid(stream)) return 0;
    stream->in_call = true;
    stream_clock_t clock = {0};
    play_bounds(stream, &clock, &low, &high);
    uint64_t frames = stream->reached ?
        (stream->ticks * STREAM_TICK_SAMPLES * stream->pitch_mul) >> stream->pitch_shift : 0;
    stream->in_call = false;
    return frames;
}

uint32_t afx_stream_queued(afx_stream_t *stream) {
    uint64_t low, high;
    if (!valid(stream)) return 0;
    stream->in_call = true;
    stream_clock_t clock = {0};
    play_bounds(stream, &clock, &low, &high);
    uint64_t written = stream->committed + pending_bytes(stream);
    stream->in_call = false;
    return high < written ? (uint32_t)bytes_to_frames(stream, written - high) : 0;
}

uint32_t afx_stream_underruns(afx_stream_t *stream) {
    return valid(stream) ? stream->underruns : 0;
}

int afx_stream_gain(afx_stream_t *stream, uint8_t gain) {
    if (!valid(stream)) return -AFX_INVALID_HANDLE;
    stream->gain = gain;
    return stream->instance ? afx_instance_gain(stream->instance, gain) : AFX_OK;
}

int afx_stream_pan(afx_stream_t *stream, uint32_t channel, uint8_t pan) {
    if (!valid(stream)) return -AFX_INVALID_HANDLE;
    if (channel >= stream->channels || pan > 31) return -AFX_BAD_BOUNDS;
    /* The flow's setup holds the pan a start begins with, so only a playing
     * stream takes a new one. */
    if (!stream->instance) return -AFX_INVALID_HANDLE;
    uint16_t word = direct_word(pan);
    stream->pan[channel] = pan;
    return afx_instance_patch(stream->instance, (uint8_t)channel, 1u << AFX_FIELD_DIRECT, &word);
}

afx_instance_t afx_stream_instance(afx_stream_t *stream) {
    return valid(stream) ? stream->instance : 0;
}
