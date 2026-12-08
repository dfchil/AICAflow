/* Writes the splash's sound, a short fanfare, as an AICAflow bank and flow:
 *   splash_sound out.afb out.afx
 *
 * It spells the name: A and C, the name's note letters, are the third and the
 * fifth of F major, the chord the logo lands on at 2.0 s.
 *
 *   0-1.2 s   the bloom: sixteen voices start in unison on middle C and glide
 *             out into the chord, swelling as their filters open, while a
 *             pulse train speeds up under them;
 *   1.2 s     the train's last strike rings the DSP's resonators softly;
 *   1.2-1.7 s A-C-A in brass, each note panned towards its letter;
 *   1.7-2.0 s "flow": an arpeggio up the chord, left to right, then a breath;
 *   2.0 s     the landing: the chord in 22 brass voices and a boom falling an
 *             octave and a fifth. Both are sent softly into the resonators,
 *             tuned to the chord, which ring with it;
 *   2.0-3.9 s the chord darkens and rings out as the logo holds and fades.
 *
 * All of it is NOTE, PATCH and KEYOFF events on raw AICA register words, so
 * the ARM7 plays it from the flow by itself: pitch glides, filter envelopes,
 * pan, levels and DSP sends. The bank is one looped single cycle of a soft
 * sawtooth and one 64-frame pulse, 672 bytes. The DSP program, the resonators
 * and a small room, is resonator_room in src/splash_audio.c. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <aicaflow/codec.h>

#include "afx_compile_c.h"

#define TICK_RATE 1000u /* ticks per second */
#define END_TICK 3900u  /* after the last release */
#define CYCLE 256u      /* frames in the single-cycle waveform */
#define HARMONICS 14
#define MAX_EVENTS 8000
#define PULSE_FRAMES 64u
#define PI 3.14159265358979323846

/* Channels: each part has its own, so nothing is stolen. */
#define PAD_CH 0u    /* 16: eight detuned pairs */
#define PULSE_CH 16u /* 2, alternating */
#define MOTIF_CH 18u /* 9: three notes of three voices */
#define RUN_CH 27u   /* 6 */
#define HIT_CH 33u   /* 22: eleven detuned pairs */
#define BOOM_CH 55u  /* 2 */

#define LAND 2000u   /* the landing, as the picture's */
#define KEYOFF 3400u /* the chord's release, before the fade-out */

/* Zones, the setups the notes start from. */
enum { ZONE_PAD, ZONE_PULSE, ZONE_BRASS, ZONE_LANDING };

/* F major with a ninth: the bloom's eight notes and the landing's eleven. */
static const int pad_notes[8] = {41, 48, 53, 55, 57, 60, 65, 69};
static const int hit_notes[11] = {29, 41, 48, 53, 55, 57, 60, 65, 69, 72, 79};
#define BOOM_NOTE 17
/* Levels: attenuation in dB at the notes' loudest. */
#define PAD_DB 18.0
#define MOTIF_DB 13.0
#define RUN_DB 16.0
#define HIT_DB 23.0
#define BOOM_DB 4.0
/* Brass: the filter opens fast from dark to OPEN, falls back to HOLD, then
 * slowly to REST. */
#define BRASS_OPEN_HZ 3600.0
#define BRASS_HOLD_HZ 1500.0
#define BRASS_REST_HZ 900.0
#define BRASS_FAR 23u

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

/* OCT/FNS for a playback ratio in cents, for the one-shot pulse. */
static uint16_t ratio_word(double cents) {
    double ratio = pow(2.0, cents / 1200.0);
    int octave = (int)floor(log2(ratio));
    int fns = (int)lround(1024.0 * (ratio / pow(2.0, octave) - 1.0));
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

/* DISDL and DIPAN: the direct level and the pan, -15..15. */
static uint16_t direct_word(unsigned disdl, int pan) {
    if (pan > 15) pan = 15;
    if (pan < -15) pan = -15;
    return (uint16_t)(disdl << 8 | (pan < 0 ? 16u | (unsigned)-pan : (unsigned)pan));
}

/* TL, 0.375 dB steps. */
static int tl_of(double db) {
    int tl = (int)lround(db / 0.375);
    return tl < 0 ? 0 : tl > 255 ? 255 : tl;
}
#define FILTER_Q 4u /* MIX bits 0-4; LPOFF and VOFF clear */
static uint16_t mix_word(double db) { return (uint16_t)(tl_of(db) << 8 | FILTER_Q); }

static int add(afx_c_event_t event) {
    if (event_count == MAX_EVENTS) return -1;
    event.order = event_count;
    events[event_count++] = event;
    return 0;
}

static int keyoff(unsigned channel, unsigned tick) {
    return add((afx_c_event_t){.tick = tick, .opcode = AFX_OP_KEYOFF, .channel = (uint8_t)channel});
}

/* A brass note: it starts 70 cents flat and scoops up into the pitch over
 * 24 ms (see scoop) while the filter opens. */
static afx_c_event_t brass(unsigned zone, unsigned channel, unsigned tick, double cents, int pan, double db,
                           double open_hz) {
    afx_c_event_t n = {.tick = tick, .opcode = AFX_OP_NOTE, .channel = (uint8_t)channel, .setup = (uint16_t)zone,
                       .mask = (1u << AFX_FIELD_PITCH) | (1u << AFX_FIELD_DIRECT) | (1u << AFX_FIELD_MIX) |
                               (1u << AFX_FIELD_FILTER_LEVEL1)};
    n.fields[AFX_FIELD_PITCH] = pitch_word(cents - 70.0);
    n.fields[AFX_FIELD_DIRECT] = direct_word(13u, pan);
    n.fields[AFX_FIELD_MIX] = mix_word(db);
    n.fields[AFX_FIELD_FILTER_LEVEL1] = cutoff_word(open_hz);
    return n;
}

static int scoop(unsigned channel, unsigned tick, double cents) {
    static const double steps[] = {-35.0, -12.0, -4.0, 0.0};
    for (unsigned i = 0; i < 4; ++i) {
        afx_c_event_t p = {.tick = tick + 6u * (i + 1u), .opcode = AFX_OP_PATCH, .channel = (uint8_t)channel,
                           .mask = 1u << AFX_FIELD_PITCH};
        p.fields[AFX_FIELD_PITCH] = pitch_word(cents + steps[i]);
        if (add(p)) return -1;
    }
    return 0;
}

/* The bloom: eight detuned pairs from one unison note out to the chord,
 * spreading across the stereo field, swelling to the motif, lifting at the
 * landing and settling. Each voice runs on its own phase of the 8 ms control
 * grid, so a tick carries a few PATCHes instead of all sixteen. */
static int add_bloom(void) {
    for (unsigned v = 0; v < 16; ++v) {
        unsigned channel = PAD_CH + v, tone = v / 2;
        int pair = v & 1 ? 1 : -1;
        double from = 6000.0 + 15.0 * jitter(), to = pad_notes[tone] * 100.0 + pair * 7.0;
        int side = tone & 1 ? 1 : -1, pan_to = side * (int)lround(2.0 + tone * 1.4) + pair * 2;
        afx_c_event_t n = {.tick = 0, .opcode = AFX_OP_NOTE, .channel = (uint8_t)channel, .setup = ZONE_PAD,
                           .mask = (1u << AFX_FIELD_PITCH) | (1u << AFX_FIELD_LFO) | (1u << AFX_FIELD_DIRECT) |
                                   (1u << AFX_FIELD_MIX)};
        n.fields[AFX_FIELD_PITCH] = pitch_word(from);
        /* LFOF 9..14 (0.8-1.9 Hz), a triangle pitch LFO of about 7 cents. */
        n.fields[AFX_FIELD_LFO] = (uint16_t)((9u + v % 6u) << 10 | 2u << 8 | 1u << 5);
        n.fields[AFX_FIELD_DIRECT] = direct_word(13u, 0);
        n.fields[AFX_FIELD_MIX] = mix_word(60.0);
        if (add(n)) return -1;
        uint16_t pitch = n.fields[AFX_FIELD_PITCH], direct = n.fields[AFX_FIELD_DIRECT], mix = n.fields[AFX_FIELD_MIX];
        const unsigned off = KEYOFF + (unsigned)lround(60.0 + 50.0 * jitter());
        for (unsigned t = 8u + 2u * (v % 4u); t < off; t += 8u) {
            double g = smootherstep((t - 150.0) / 1000.0);
            double db = PAD_DB + 34.0 * pow(1.0 - smootherstep(t / 1150.0), 1.6);
            if (t >= LAND) db = PAD_DB - 2.0 + 6.0 * smootherstep((t - LAND) / 1200.0);
            afx_c_event_t p = {.tick = t, .opcode = AFX_OP_PATCH, .channel = (uint8_t)channel};
            uint16_t word = pitch_word(from + (to - from) * g);
            if (word != pitch) {
                p.mask |= 1u << AFX_FIELD_PITCH;
                p.fields[AFX_FIELD_PITCH] = pitch = word;
            }
            word = direct_word(13u, (int)lround(pan_to * g));
            if (word != direct) {
                p.mask |= 1u << AFX_FIELD_DIRECT;
                p.fields[AFX_FIELD_DIRECT] = direct = word;
            }
            word = mix_word(db);
            if (word != mix) {
                p.mask |= 1u << AFX_FIELD_MIX;
                p.fields[AFX_FIELD_MIX] = mix = word;
            }
            if (p.mask && add(p)) return -1;
        }
        if (keyoff(channel, off)) return -1;
    }
    return 0;
}

/* One strike of the pulse, unfiltered, to the resonators, with a dry tick. */
static int strike(unsigned channel, unsigned tick, double cents, double db, int pan) {
    afx_c_event_t n = {.tick = tick, .opcode = AFX_OP_NOTE, .channel = (uint8_t)channel, .setup = ZONE_PULSE,
                       .mask = (1u << AFX_FIELD_PITCH) | (1u << AFX_FIELD_DIRECT) | (1u << AFX_FIELD_MIX)};
    n.fields[AFX_FIELD_PITCH] = ratio_word(cents);
    n.fields[AFX_FIELD_DIRECT] = direct_word(10u, pan);
    n.fields[AFX_FIELD_MIX] = (uint16_t)(tl_of(db) << 8 | 0x20u); /* LPOFF */
    if (add(n)) return -1;
    return keyoff(channel, tick + 10u);
}

/* The pulse train: from 100 ms, gaps shrinking by 18% each time towards
 * 1.2 s, quieter and an octave lower at first, brightening as it speeds up,
 * alternating a little left and right; then one softer strike at 1.2 s. */
static int add_pulses(void) {
    const double start = 100.0, land = 1200.0, ratio = 0.82;
    double gap = (land - start) * (1.0 - ratio), t = start;
    unsigned count = 0;
    for (double g = gap; g >= 24.0; g *= ratio) ++count;
    for (unsigned k = 0; k < count; ++k, t += gap, gap *= ratio) {
        double u = (double)k / count;
        if (strike(PULSE_CH + (k & 1u), (unsigned)lround(t), -1200.0 * (1.0 - u), 30.0 - 20.0 * u, k & 1 ? 4 : -4))
            return -1;
    }
    return strike(PULSE_CH, (unsigned)land, 0.0, 16.0, 0);
}

/* A-C-A, an octave below the letters' A4 and C5, panned towards where the
 * letters stand; each note a detuned pair and the octave below. */
static int add_motif(void) {
    static const int notes[3] = {57, 60, 57};
    static const unsigned at[3] = {1200, 1360, 1520}, len[3] = {140, 140, 150};
    static const int pans[3] = {-7, -2, 3};
    for (unsigned i = 0; i < 3; ++i) {
        for (unsigned v = 0; v < 3; ++v) {
            unsigned channel = MOTIF_CH + 3u * i + v;
            double cents = (notes[i] - (v == 2 ? 12 : 0)) * 100.0 + (v == 0 ? -6.0 : v == 1 ? 6.0 : 0.0);
            afx_c_event_t n = brass(ZONE_BRASS, channel, at[i], cents, pans[i] + (v == 0 ? -1 : v == 1 ? 1 : 0),
                                    MOTIF_DB + (v == 2 ? 5.0 : 0.0), BRASS_OPEN_HZ);
            if (add(n) || scoop(channel, at[i], cents) || keyoff(channel, at[i] + len[i])) return -1;
        }
    }
    return 0;
}

/* "flow": F3 to C5 up the chord, 45 ms apart, left to right. */
static int add_run(void) {
    static const int notes[6] = {53, 57, 60, 65, 69, 72};
    for (unsigned i = 0; i < 6; ++i) {
        unsigned tick = 1700u + 45u * i;
        double cents = notes[i] * 100.0;
        afx_c_event_t n = brass(ZONE_BRASS, RUN_CH + i, tick, cents, -12 + (int)lround(24.0 * i / 5.0),
                                RUN_DB - i * 0.5, BRASS_OPEN_HZ * 0.8);
        if (add(n) || scoop(RUN_CH + i, tick, cents) || keyoff(RUN_CH + i, tick + 80u)) return -1;
    }
    return 0;
}

/* The landing: the chord in detuned brass pairs, the bass near the centre and
 * higher notes wider, decaying slowly and shimmering; it goes to the
 * resonators as well as the room. */
static int add_landing(void) {
    for (unsigned v = 0; v < 22; ++v) {
        unsigned channel = HIT_CH + v, tone = v / 2;
        int pair = v & 1 ? 1 : -1;
        double cents = hit_notes[tone] * 100.0 + pair * 5.0;
        int pan = (tone & 1 ? 1 : -1) * (int)lround(tone * 1.2) + pair * 2;
        double db = HIT_DB + (tone < 2 ? -3.0 : tone > 8 ? 3.0 : 0.0);
        afx_c_event_t n = brass(ZONE_LANDING, channel, LAND, cents, pan, db, BRASS_OPEN_HZ);
        n.mask |= (1u << AFX_FIELD_ENV_AD) | (1u << AFX_FIELD_LFO);
        n.fields[AFX_FIELD_ENV_AD] = (uint16_t)(5u << 11 | 31u); /* D2R 5: a slow decay */
        n.fields[AFX_FIELD_LFO] = (uint16_t)((10u + v % 5u) << 10 | 2u << 8 | 1u << 5);
        if (add(n) || scoop(channel, LAND, cents) || keyoff(channel, KEYOFF + (unsigned)lround(40.0 * jitter() + 40.0)))
            return -1;
    }
    return 0;
}

/* The boom: two voices falling an octave and a fifth into F0 over 200 ms. */
static int add_boom(void) {
    for (unsigned v = 0; v < 2; ++v) {
        unsigned channel = BOOM_CH + v;
        double cents = BOOM_NOTE * 100.0 + (v ? 8.0 : -8.0);
        afx_c_event_t n = brass(ZONE_LANDING, channel, LAND, cents + 1900.0, v ? 2 : -2, BOOM_DB, 500.0);
        n.mask |= 1u << AFX_FIELD_ENV_AD;
        n.fields[AFX_FIELD_ENV_AD] = (uint16_t)(9u << 11 | 31u);
        if (add(n)) return -1;
        for (unsigned t = 8; t <= 200; t += 8) {
            afx_c_event_t p = {.tick = LAND + t, .opcode = AFX_OP_PATCH, .channel = (uint8_t)channel,
                               .mask = 1u << AFX_FIELD_PITCH};
            p.fields[AFX_FIELD_PITCH] = pitch_word(cents + 1900.0 * pow(1.0 - t / 200.0, 2.0));
            if (add(p)) return -1;
        }
        if (keyoff(channel, KEYOFF)) return -1;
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
    if (argc != 3) {
        fprintf(stderr, "usage: %s out.afb out.afx\n", argv[0]);
        return 2;
    }
    uint8_t saw[CYCLE * 2], click[PULSE_FRAMES * 2];
    soft_sawtooth(saw);
    sinc_pulse(click);

    const uint32_t envelope_mask = (1u << AFX_FIELD_ENV_AD) | (1u << AFX_FIELD_ENV_DR);
    const uint32_t filter_mask = (1u << AFX_FIELD_FILTER_LEVEL0) | (1u << AFX_FIELD_FILTER_LEVEL1) |
                                 (1u << AFX_FIELD_FILTER_LEVEL2) | (1u << AFX_FIELD_FILTER_LEVEL3) |
                                 (1u << AFX_FIELD_FILTER_LEVEL4) | (1u << AFX_FIELD_FILTER_AD) |
                                 (1u << AFX_FIELD_FILTER_DR);
    const afx_c_sample_t looped = {saw, sizeof(saw), CYCLE, AFX_PCM16, 69, 1, 0, CYCLE - 1, 0, 44100};
    afx_c_zone_t zones[4] = {
        /* The bloom's looped cycle, to the room (MIXS0) at IMXL 11, -12 dB. */
        [ZONE_PAD] = {.sample = looped, .key_max = 127, .velocity_max = 127, .dsp_send = 0xb0,
                      .setup_mask = envelope_mask | filter_mask},
        /* The pulse, played once, to the resonators (MIXS1) at IMXL 15. */
        [ZONE_PULSE] = {.sample = {click, sizeof(click), PULSE_FRAMES, AFX_PCM16, 69, 0, 0, PULSE_FRAMES - 1, 0,
                                   44100},
                        .key_max = 127, .velocity_max = 127, .dsp_send = 0xf1, .setup_mask = envelope_mask},
        /* Brass for the motif and the run, to the room at IMXL 11. */
        [ZONE_BRASS] = {.sample = looped, .key_max = 127, .velocity_max = 127, .dsp_send = 0xb0,
                        .setup_mask = envelope_mask | filter_mask},
    };
    afx_c_zone_t *zone = &zones[ZONE_PAD];
    zone->setup[AFX_FIELD_ENV_AD] = 0x001f;        /* AR 31: the swell is TL's */
    zone->setup[AFX_FIELD_ENV_DR] = 0x3c00 | 14u;  /* KRS off, DL 0, RR 14 */
    zone->setup[AFX_FIELD_FILTER_LEVEL0] = cutoff_word(250);  /* dark at key-on */
    zone->setup[AFX_FIELD_FILTER_LEVEL1] = cutoff_word(3000); /* opening over about a second */
    zone->setup[AFX_FIELD_FILTER_LEVEL2] = cutoff_word(3000);
    zone->setup[AFX_FIELD_FILTER_LEVEL3] = cutoff_word(1800);
    zone->setup[AFX_FIELD_FILTER_LEVEL4] = cutoff_word(600);  /* closing on release */
    zone->setup[AFX_FIELD_FILTER_AD] = 18u << 8 | 31u;        /* FAR 18 */
    zone->setup[AFX_FIELD_FILTER_DR] = 11u << 8 | 16u;        /* FD2R 11, FRR 16 */
    zones[ZONE_PULSE].setup[AFX_FIELD_ENV_AD] = 0x001f;
    zones[ZONE_PULSE].setup[AFX_FIELD_ENV_DR] = 0x3c00 | 31u;
    zone = &zones[ZONE_BRASS];
    zone->setup[AFX_FIELD_ENV_AD] = 0x001f;
    zone->setup[AFX_FIELD_ENV_DR] = 0x3c00 | 18u; /* RR 18: a quick release */
    zone->setup[AFX_FIELD_FILTER_LEVEL0] = cutoff_word(220);
    zone->setup[AFX_FIELD_FILTER_LEVEL1] = cutoff_word(BRASS_OPEN_HZ);
    zone->setup[AFX_FIELD_FILTER_LEVEL2] = cutoff_word(BRASS_HOLD_HZ);
    zone->setup[AFX_FIELD_FILTER_LEVEL3] = cutoff_word(BRASS_REST_HZ);
    zone->setup[AFX_FIELD_FILTER_LEVEL4] = cutoff_word(400);
    zone->setup[AFX_FIELD_FILTER_AD] = (uint16_t)(BRASS_FAR << 8 | 22u); /* FAR 23, FD1R 22 */
    zone->setup[AFX_FIELD_FILTER_DR] = 12u << 8 | 18u;                  /* FD2R 12, FRR 18 */
    /* The landing's brass is the same, but sent to the resonators at IMXL 6:
     * the chord's notes are the combs' tunings, so a soft send rings them. */
    zones[ZONE_LANDING] = zones[ZONE_BRASS];
    zones[ZONE_LANDING].dsp_send = 0x61;

    if (add_bloom() || add_pulses() || add_motif() || add_run() || add_landing() || add_boom()) {
        fprintf(stderr, "splash_sound: too many events\n");
        return 1;
    }
    afx_c_output_t out = {0};
    if (afx_c_compile_events(events, event_count, END_TICK, TICK_RATE, zones, 4, &out)) {
        fprintf(stderr, "splash_sound: the flow did not compile\n");
        return 1;
    }
    FILE *afb = fopen(argv[1], "wb"), *afx = fopen(argv[2], "wb");
    int ok = afb && afx && fwrite(out.afb, 1, out.afb_bytes, afb) == out.afb_bytes &&
             fwrite(out.afx, 1, out.afx_bytes, afx) == out.afx_bytes;
    if (afb) ok &= fclose(afb) == 0;
    if (afx) ok &= fclose(afx) == 0;
    if (!ok) {
        fprintf(stderr, "splash_sound: cannot write the output\n");
        return 1;
    }
    printf("splash_sound: %u events, bank %u bytes, flow %u bytes\n", event_count, out.afb_bytes, out.afx_bytes);
    afx_c_output_free(&out);
    return 0;
}
