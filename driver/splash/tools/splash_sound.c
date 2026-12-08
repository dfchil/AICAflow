/* Writes the splash's sound as an AICAflow bank and flow:
 *   splash_sound bloom|pulse|bloom_pulse fixed|follow out.afb out.afx
 *
 * bloom:
 * Thirty-two AICA voices start together on one note near middle C, at the
 * centre, and bloom outwards: each glides to its note of a wide F major add-9
 * chord over five octaves, while the pan spreads them across the stereo field
 * (low notes near the centre, each detuned pair split left and right). Every
 * voice's low-pass filter envelope opens from dark to bright as the chord
 * forms, a slow pitch LFO keeps the pairs shimmering, and the program sends
 * all of it to the DSP's room reverb. The levels build for three seconds,
 * the chord landing as the logo turns into place; the key-offs let it ring
 * out with the fade-out.
 *
 * All motion is authored here as NOTE, PATCH and KEYOFF events on raw AICA
 * register words, so the ARM7 plays it from the flow by itself. The source is
 * one looped single cycle of a soft sawtooth, 512 bytes of bank.
 *
 * pulse: no bloom. One 64-frame sinc pulse, the logo's, struck again and again
 * in an accelerating train whose gaps shrink geometrically towards the
 * landing, where it strikes once more at full strength. It goes to MIXS1,
 * where the program's DSP rings it through three resonators tuned to the
 * chord, which feed a room.
 *
 * bloom_pulse: both, the bloom growing out of the ringing pulses.
 *
 * follow, rather than fixed, leaves the program to steer pan, level and send
 * per lane from the picture: the bloom has no authored pan, a little less
 * swell and the full reverb send; the pulse starts less quiet, since the
 * distance now takes its level down, and its dry tick is louder, so it can be
 * heard moving with the chip.
 *
 * Every flow carries a lane map: chord tone t's pair of voices is lane t, the
 * pulse voices lane 16. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <aicaflow/codec.h>

#include "afx_compile_c.h"

#define TICK_RATE 1000u    /* ticks per second */
#define END_TICK 6500u     /* after the last release */
#define STEP_TICKS 8u      /* control rate of the glides and fades */
#define CYCLE 256u         /* frames in the single-cycle waveform */
#define HARMONICS 14       /* C6 x 14 stays under 22.05 kHz */
#define VOICES 32
#define MAX_EVENTS 40000
#define PULSE_FRAMES 64u
#define PULSE_LANE 16u     /* lanes 0-15 are the chord tones */
#define PI 3.14159265358979323846

/* F major add 9, spread over five octaves; each note is played by a detuned pair. */
static const int chord[VOICES / 2] = {29, 36, 41, 48, 55, 57, 60, 64, 65, 67, 69, 72, 76, 79, 81, 84};
#define START_NOTE 60.0

typedef struct {
    double from_cents, to_cents; /* pitch, cents from MIDI note 0 */
    int pan_to;                  /* DIPAN steps at the end, -15..15 */
    int base_tl;                 /* attenuation once swelled, 0.375 dB steps */
    unsigned glide_start, glide_end, keyoff;
} voice_t;

static afx_c_event_t events[MAX_EVENTS];
static uint32_t event_count;

static uint32_t seed = 0x41494341u; /* "AICA" */
static double jitter(void) { /* -1..1, the same every build */
    seed = seed * 1664525u + 1013904223u;
    return (double)(seed >> 8) / (double)(1u << 23) - 1.0;
}

static double smootherstep(double u) {
    u = u < 0 ? 0 : u > 1 ? 1 : u;
    return u * u * u * (u * (u * 6 - 15) + 10);
}

/* OCT/FNS for a pitch in cents, playing the CYCLE-frame loop. */
static uint16_t pitch_word(double cents) {
    double hz = 440.0 * pow(2.0, (cents - 6900.0) / 1200.0);
    double ratio = hz * CYCLE / 44100.0;
    int octave = (int)floor(log2(ratio));
    int fns = (int)(1024.0 * (ratio / pow(2.0, octave) - 1.0));
    if (octave < -8) octave = -8;
    if (octave > 7) octave = 7;
    if (fns < 0) fns = 0;
    if (fns > 1023) fns = 1023;
    return (uint16_t)(((octave & 15) << 11) | fns);
}

/* The filter level word for a cutoff: c = 2 sin(pi f / 44100) as (exponent << 9) | (mantissa - 512). */
static uint16_t cutoff_word(double hz) {
    double c = 2.0 * sin(PI * hz / 44100.0);
    int exponent = (int)floor(log2(c)) + 16;
    int mantissa = (int)(c * pow(2.0, 25 - exponent));
    if (exponent < 0) return 0;
    if (exponent > 15) return 0x1fff;
    return (uint16_t)((exponent << 9) | (mantissa - 512));
}

#define DISDL 13u /* direct level, -6 dB */
static uint16_t direct_word(int pan) {
    return (uint16_t)(DISDL << 8 | (pan < 0 ? 16u | (unsigned)-pan : (unsigned)pan));
}

#define FILTER_Q 6u /* MIX bits 0-4; LPOFF and VOFF clear */
static uint16_t mix_word(int tl) { return (uint16_t)((tl > 255 ? 255 : tl) << 8 | FILTER_Q); }

static int add(afx_c_event_t event) {
    if (event_count == MAX_EVENTS) return -1;
    event.order = event_count;
    events[event_count++] = event;
    return 0;
}

/* Attenuation the swell adds at time t (ms), 0.375 dB steps: a crescendo from
 * near silence over 3 s, peaking as the chord lands, then a slight settling of
 * 3 dB until the key-offs. */
static double swell_db = 66.0;
static int swell_tl(unsigned t) {
    if (t < 3000) {
        double u = t / 3000.0;
        return (int)lround(swell_db * pow(1.0 - u, 1.8) / 0.375);
    }
    if (t > 3800) return (int)lround(3.0 * smootherstep((t - 3800) / 1400.0) / 0.375);
    return 0;
}

/* The lane map goes between the setups and the stream: one byte per local
 * channel, padded to four. The header moves the stream along, and the control
 * identity follows the new image. */
static int add_lane_map(afx_c_output_t *out, const uint8_t *lanes, uint32_t channels) {
    uint8_t *afx = out->afx;
    uint32_t image_at = afx_read32(afx + 16), image_bytes = afx_read32(afx + 20);
    uint32_t stream_at = afx_read32(afx + 24), setups_end = afx_read32(afx + 36) * AFX_SETUP_BYTES;
    uint32_t pad = (channels + 3u) & ~3u;
    if (afx_read32(afx + 64) != channels || stream_at != setups_end ||
        image_at + image_bytes != out->afx_bytes) return -1;
    uint8_t *grown = realloc(afx, out->afx_bytes + pad);
    if (!grown) return -1;
    uint8_t *image = grown + image_at;
    memmove(image + stream_at + pad, image + stream_at, image_bytes - stream_at);
    memset(image + stream_at, 0, pad);
    memcpy(image + stream_at, lanes, channels);
    out->afx = grown;
    out->afx_bytes += pad;
    image_bytes += pad;
    afx_write32(grown + 8, out->afx_bytes);
    afx_write32(grown + 12, afx_read32(grown + 12) | AFX_FLAG_LANES);
    afx_write32(grown + 20, image_bytes);
    afx_write32(grown + 24, stream_at + pad);
    afx_write32(grown + 32, afx_control_id(image, image_bytes));
    return 0;
}

/* The pulse's playback pitch word: ratio 2^(cents / 1200) of its own rate, an
 * octave down at most. */
static uint16_t ratio_word(double cents) {
    double ratio = pow(2.0, cents / 1200.0);
    int octave = ratio < 1.0 ? -1 : 0;
    int fns = (int)lround(1024.0 * (ratio / pow(2.0, octave) - 1.0));
    if (fns > 1023) fns = 1023;
    return (uint16_t)(((octave & 15) << 11) | fns);
}

/* The pulse train: the first strike at PULSE_START ms, then gaps shrinking by
 * PULSE_RATIO, a series that converges on the landing at PULSE_LAND; the train
 * stops once a gap would be shorter than PULSE_MIN_GAP, and the landing is
 * struck at full strength. Each strike is a NOTE of the 64-frame pulse,
 * alternating between two channels. Early strikes are quieter and an octave
 * lower, so darker; they brighten as they speed up. */
#define PULSE_START 300.0
#define PULSE_LAND 3600.0
#define PULSE_RATIO 0.85
#define PULSE_MIN_GAP 28.0
#define PULSE_DISDL 9u        /* a dry tick under the ringing, -18 dB */
#define PULSE_FOLLOW_DISDL 11u /* -12 dB, to hear it move */
static int add_pulses(uint8_t first_channel, double softer_db, int follow) {
    double gap = (PULSE_LAND - PULSE_START) * (1.0 - PULSE_RATIO), t = PULSE_START;
    unsigned count = 0;
    for (double g = gap; g >= PULSE_MIN_GAP; g *= PULSE_RATIO) ++count;
    for (unsigned k = 0; k <= count; ++k) {
        int landing = k == count;
        unsigned tick = landing ? (unsigned)PULSE_LAND : (unsigned)lround(t);
        double progress = (double)k / count;
        /* Following, the distance takes about 11 dB off the first strikes. */
        double first_db = follow ? 19.0 : 30.0;
        int tl = (int)lround(((landing ? 0.0 : first_db - (first_db - 8.0) * progress) + softer_db) / 0.375);
        uint8_t channel = (uint8_t)(first_channel + (k & 1u));
        afx_c_event_t note = {.tick = tick, .opcode = AFX_OP_NOTE, .channel = channel, .setup = 1,
                              .mask = (1u << AFX_FIELD_PITCH) | (1u << AFX_FIELD_DIRECT) | (1u << AFX_FIELD_MIX)};
        note.fields[AFX_FIELD_PITCH] = ratio_word(landing ? 0.0 : -1200.0 * (1.0 - progress));
        note.fields[AFX_FIELD_DIRECT] = (uint16_t)((follow ? PULSE_FOLLOW_DISDL : PULSE_DISDL) << 8);
        note.fields[AFX_FIELD_MIX] = (uint16_t)(tl << 8 | 0x20u); /* LPOFF: the pulse unfiltered */
        if (add(note)) return -1;
        if (add((afx_c_event_t){.tick = tick + 10u, .opcode = AFX_OP_KEYOFF, .channel = channel})) return -1;
        t += gap;
        gap *= PULSE_RATIO;
    }
    return 0;
}

static void soft_sawtooth(uint8_t pcm[CYCLE * 2]) {
    /* Harmonics falling as 1/n, tapered above the eighth. */
    double wave[CYCLE], peak = 0;
    for (unsigned i = 0; i < CYCLE; ++i) {
        double x = 0;
        for (int n = 1; n <= HARMONICS; ++n) {
            double taper = n <= 8 ? 1.0 : 0.5 + 0.5 * cos(PI * (n - 8) / (HARMONICS - 7));
            x += sin(2 * PI * n * i / CYCLE) * taper / n;
        }
        wave[i] = x;
        if (fabs(x) > peak) peak = fabs(x);
    }
    for (unsigned i = 0; i < CYCLE; ++i) {
        int16_t s = (int16_t)lround(wave[i] / peak * 26000.0);
        pcm[2 * i] = (uint8_t)s;
        pcm[2 * i + 1] = (uint8_t)((uint16_t)s >> 8);
    }
}

/* The logo's pulse as a sound: a sinc cut off at 2.5 kHz under a Hann window,
 * a soft tock that puts its energy where the resonators ring. */
static void sinc_pulse(uint8_t pcm[PULSE_FRAMES * 2]) {
    const double centre = (PULSE_FRAMES - 1) / 2.0, cutoff = 2500.0 / 44100.0;
    for (unsigned i = 0; i < PULSE_FRAMES; ++i) {
        double x = i - centre, s = x == 0 ? 1.0 : sin(2 * PI * cutoff * x) / (2 * PI * cutoff * x);
        double window = 0.5 - 0.5 * cos(2 * PI * (i + 0.5) / PULSE_FRAMES);
        int16_t v = (int16_t)lround(30000.0 * s * window);
        pcm[2 * i] = (uint8_t)v;
        pcm[2 * i + 1] = (uint8_t)((uint16_t)v >> 8);
    }
}

int main(int argc, char **argv) {
    static const char *const sounds[] = {"bloom", "pulse", "bloom_pulse"};
    int sound = -1, follow = -1;
    for (int i = 0; argc == 5 && i < 3; ++i)
        if (!strcmp(argv[1], sounds[i])) sound = i;
    if (argc == 5) follow = !strcmp(argv[2], "follow") ? 1 : !strcmp(argv[2], "fixed") ? 0 : -1;
    if (sound < 0 || follow < 0) {
        fprintf(stderr, "usage: %s bloom|pulse|bloom_pulse fixed|follow out.afb out.afx\n", argv[0]);
        return 2;
    }
    const int bloom = sound != 1, pulse = sound != 0;
    /* Following, the program adds the distance: the swell starts nearer, and
     * the send starts at full so the program can bring it down. */
    if (follow) swell_db = 54.0;

    uint8_t saw[CYCLE * 2], click[PULSE_FRAMES * 2];
    soft_sawtooth(saw);
    sinc_pulse(click);

    /* Zone 0: the looped cycle, sent to MIXS0 for the room reverb, with the
     * envelopes and the filter sweep in its setup template. */
    afx_c_zone_t zones[2] = {{
        .sample = {saw, sizeof(saw), CYCLE, AFX_PCM16, 69, 1, 0, CYCLE - 1, 0, 44100},
        .key_max = 127, .velocity_max = 127,
        .dsp_send = follow ? 0xf0 : 0xb0, /* IMXL 15 (0 dB) or 11 (-12 dB) to MIXS0 */
        .setup_mask = (1u << AFX_FIELD_ENV_AD) | (1u << AFX_FIELD_ENV_DR) |
                      (1u << AFX_FIELD_FILTER_LEVEL0) | (1u << AFX_FIELD_FILTER_LEVEL1) |
                      (1u << AFX_FIELD_FILTER_LEVEL2) | (1u << AFX_FIELD_FILTER_LEVEL3) |
                      (1u << AFX_FIELD_FILTER_LEVEL4) | (1u << AFX_FIELD_FILTER_AD) |
                      (1u << AFX_FIELD_FILTER_DR),
    }, {
        /* Zone 1: the pulse, played once, to MIXS1 and the DSP's resonators. */
        .sample = {click, sizeof(click), PULSE_FRAMES, AFX_PCM16, 69, 0, 0, PULSE_FRAMES - 1, 0, 44100},
        .key_max = 127, .velocity_max = 127,
        .dsp_send = 0xf1, /* IMXL 15 to MIXS1 */
        .setup_mask = (1u << AFX_FIELD_ENV_AD) | (1u << AFX_FIELD_ENV_DR),
    }};
    afx_c_zone_t *zone = &zones[0];
    zone->setup[AFX_FIELD_ENV_AD] = 0x001f;         /* AR 31: the swell is TL's */
    zone->setup[AFX_FIELD_ENV_DR] = 0x3c00 | 13u;   /* KRS off, DL 0, RR 13: about a second to fade */
    zone->setup[AFX_FIELD_FILTER_LEVEL0] = cutoff_word(250);   /* dark at key-on */
    zone->setup[AFX_FIELD_FILTER_LEVEL1] = cutoff_word(6500);  /* opened by the attack */
    zone->setup[AFX_FIELD_FILTER_LEVEL2] = cutoff_word(6500);
    zone->setup[AFX_FIELD_FILTER_LEVEL3] = cutoff_word(4000);  /* mellowing while it holds */
    zone->setup[AFX_FIELD_FILTER_LEVEL4] = cutoff_word(800);   /* closing on release */
    zone->setup[AFX_FIELD_FILTER_AD] = 14u << 8 | 31u;         /* FAR 14: ~3.3 s sweep */
    zone->setup[AFX_FIELD_FILTER_DR] = 10u << 8 | 14u;         /* FD2R 10, FRR 14 */
    zones[1].setup[AFX_FIELD_ENV_AD] = 0x001f;
    zones[1].setup[AFX_FIELD_ENV_DR] = 0x3c00 | 31u;

    voice_t voices[VOICES];
    for (int v = 0; v < VOICES; ++v) {
        int tone = v / 2, pair = v & 1 ? 1 : -1;
        voice_t *x = &voices[v];
        x->from_cents = START_NOTE * 100.0 + 18.0 * jitter();
        x->to_cents = chord[tone] * 100.0 + pair * 6.0 + 2.0 * jitter();
        /* Low notes stay near the centre; higher ones spread, alternating sides. */
        int side = tone & 1 ? 1 : -1, spread = (int)lround(tone * 8.0 / 15.0);
        x->pan_to = side * spread + pair * 2;
        if (x->pan_to > 12) x->pan_to = 12;
        if (x->pan_to < -12) x->pan_to = -12;
        /* Bass a little louder, the top quieter. */
        x->base_tl = 28 + tone * 14 / 15 + (tone < 2 ? -6 : 0);
        x->glide_start = 600u + (unsigned)lround(100.0 + 100.0 * jitter());
        x->glide_end = 3250u + (unsigned)lround(80.0 + 80.0 * jitter());
        x->keyoff = 5150u + (unsigned)lround(60.0 + 60.0 * jitter());
    }

    for (int v = 0; bloom && v < VOICES; ++v) {
        const voice_t *x = &voices[v];
        /* Following, a pair sits one pan step either side of its lane. */
        const int pair_pan = v & 1 ? 1 : -1;
        afx_c_event_t note = {.tick = 0, .opcode = AFX_OP_NOTE, .channel = (uint8_t)v, .setup = 0,
                              .mask = (1u << AFX_FIELD_PITCH) | (1u << AFX_FIELD_LFO) |
                                      (1u << AFX_FIELD_DIRECT) | (1u << AFX_FIELD_MIX)};
        note.fields[AFX_FIELD_PITCH] = pitch_word(x->from_cents);
        /* LFOF 9..14 (0.8-1.9 Hz), triangle pitch LFO of about 7 cents. */
        note.fields[AFX_FIELD_LFO] = (uint16_t)((9u + (unsigned)v % 6u) << 10 | 2u << 8 | 1u << 5);
        note.fields[AFX_FIELD_DIRECT] = direct_word(follow ? pair_pan : 0);
        note.fields[AFX_FIELD_MIX] = mix_word(255);
        if (add(note)) return 1;

        uint16_t pitch = note.fields[AFX_FIELD_PITCH], direct = note.fields[AFX_FIELD_DIRECT];
        uint16_t mix = note.fields[AFX_FIELD_MIX];
        /* Each voice runs on its own phase of the control grid, so a tick
         * carries a few PATCHes instead of all 32. */
        for (unsigned t = STEP_TICKS / 4u * (unsigned)(v % 4) + STEP_TICKS; t < x->keyoff; t += STEP_TICKS) {
            double g = smootherstep((double)(t - x->glide_start) / (x->glide_end - x->glide_start));
            if (t < x->glide_start) g = 0;
            uint16_t new_pitch = pitch_word(x->from_cents + (x->to_cents - x->from_cents) * g);
            uint16_t new_direct = follow ? direct : direct_word((int)lround(x->pan_to * g));
            uint16_t new_mix = mix_word(x->base_tl + swell_tl(t));
            afx_c_event_t patch = {.tick = t, .opcode = AFX_OP_PATCH, .channel = (uint8_t)v};
            if (new_pitch != pitch) {
                patch.mask |= 1u << AFX_FIELD_PITCH;
                patch.fields[AFX_FIELD_PITCH] = pitch = new_pitch;
            }
            if (new_direct != direct) {
                patch.mask |= 1u << AFX_FIELD_DIRECT;
                patch.fields[AFX_FIELD_DIRECT] = direct = new_direct;
            }
            if (new_mix != mix) {
                patch.mask |= 1u << AFX_FIELD_MIX;
                patch.fields[AFX_FIELD_MIX] = mix = new_mix;
            }
            if (patch.mask && add(patch)) return 1;
        }
        if (add((afx_c_event_t){.tick = x->keyoff, .opcode = AFX_OP_KEYOFF, .channel = (uint8_t)v})) return 1;
    }
    const uint8_t pulse_channel = bloom ? VOICES : 0;
    /* Over the bloom, the pulses play a little softer: the landing strike on
     * top of the full chord would clip. */
    if (pulse && add_pulses(pulse_channel, bloom ? 4.0 : 0.0, follow)) return 1;

    uint8_t lanes[VOICES + 2];
    const uint32_t channels = pulse ? pulse_channel + 2u : VOICES;
    for (uint32_t c = 0; c < channels; ++c) lanes[c] = c < pulse_channel || !pulse ? (uint8_t)(c / 2) : PULSE_LANE;

    afx_c_output_t out = {0};
    if (afx_c_compile_events(events, event_count, END_TICK, TICK_RATE, zones, 2, &out)) {
        fprintf(stderr, "splash_sound: the flow did not compile\n");
        return 1;
    }
    if (add_lane_map(&out, lanes, channels)) {
        fprintf(stderr, "splash_sound: cannot add the lane map\n");
        return 1;
    }
    FILE *afb = fopen(argv[3], "wb"), *afx = fopen(argv[4], "wb");
    int ok = afb && afx && fwrite(out.afb, 1, out.afb_bytes, afb) == out.afb_bytes &&
             fwrite(out.afx, 1, out.afx_bytes, afx) == out.afx_bytes;
    if (afb) ok &= fclose(afb) == 0;
    if (afx) ok &= fclose(afx) == 0;
    if (!ok) {
        fprintf(stderr, "splash_sound: cannot write the output\n");
        return 1;
    }
    printf("splash_sound %s %s: %u events, bank %u bytes, flow %u bytes\n", sounds[sound], argv[2], event_count,
           out.afb_bytes, out.afx_bytes);
    afx_c_output_free(&out);
    return 0;
}
