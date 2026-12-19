/* Writes the sound of enDjinn's splash, the lamp engine, as an AICAflow
 * bank and flow:
 *   endjinn_sound out.afb out.afx
 *
 * It follows enDjinn's picture (code/enj_splash_scene.c in enDjinn, whose
 * times are copied below), in milliseconds from its first frame:
 *
 *   0-300       the brass lamp glints as the room comes up, its lid clanks;
 *   300-2200    its engine runs: a chug and a tick of metal at each top of
 *               the piston, at the picture's own crank speed (lamp_hz), and
 *               the flywheel's whir rising and falling with it;
 *   800 on      the smoke, on its own timeline LAMP_PRE later: low air under
 *               it all and a deep D swelling into the logo, the smoke's
 *               swirl circling faster as it climbs, the pull into the logo;
 *   2800        it lands: a boom, a whump, a soft gong, glints on D;
 *   2800-3370   the tail's pixels shot out as sparks, ticking into place;
 *   2850-4200   the smoke lifts off: a breath of air over a bowed gong;
 *   3300        the eyes open: a glint sweeping up;
 *   4250        the blink: two ticks.
 *
 * Metal is a plate struck once and a music box's tine, both by modal
 * synthesis; the rest is a saw and a sine cycle and a noise loop through
 * the AICA's filters and envelopes. The DSP program, a hall with combs on
 * D, is hall in src/endjinn_splash.c. */
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <aicaflow/codec.h>

#include "afx_compile_c.h"

#define TICK_RATE 1000u /* ticks per second */
#define END_TICK 5800u
#define MAX_EVENTS 30000
#define PI 3.14159265358979323846

/* enDjinn's lamp runs this long before the smoke's timeline starts
 * (ENJ_SPLASH_LAMP_PRE). */
#define LAMP_PRE 800u
/* The whole sound this many dB softer than the levels below. */
#define SOFTER 1.0

#define CYCLE 256u          /* frames in the single cycles */
#define NOISE_FRAMES 8192u  /* the noise loop, 8-bit */
#define METAL_RATE 22050u   /* the plate's sample rate */
#define METAL_FRAMES 15435u /* 0.7 s */
#define METAL_HZ 220.0      /* its lowest partial, A3 */
#define TINE_RATE 22050u
#define TINE_FRAMES 17640u /* 0.8 s */
#define TINE_HZ 880.0

enum {
  Z_SAW,   /* filtered saw cycle, to the room */
  Z_SINE,  /* sine cycle, to the room */
  Z_NOISE, /* filtered noise loop, to the room */
  Z_PLATE, /* struck plate, to the combs */
  Z_BOLT,  /* struck plate, to the room */
  Z_TINE,  /* music box tine, to the combs */
  Z_GONG,  /* struck plate, long, all of it to the room */
  Z_AIR,   /* filtered noise loop, all of it to the room */
  Z_COUNT
};

static afx_c_event_t events[MAX_EVENTS];
static uint32_t event_count;
static unsigned busy[64]; /* when each channel is free again */
static bool full;

static uint32_t seed;
static double jitter(void) { /* -1..1, the same every build */
  seed = seed * 1664525u + 1013904223u;
  return (double)(seed >> 8) / (double)(1u << 23) - 1.0;
}

/* OCT/FNS for a playback ratio, 1 = the sample's frames at 44.1 kHz. */
static uint16_t ratio_word(double ratio) {
  int octave = (int)floor(log2(ratio));
  int fns = (int)lround(1024.0 * (ratio / pow(2.0, octave) - 1.0));
  if (fns > 1023) {
    octave += 1;
    fns = 0;
  }
  if (octave < -8) octave = -8;
  if (octave > 7) octave = 7;
  return (uint16_t)(((octave & 15) << 11) | fns);
}
/* A cycle's pitch: hz with CYCLE frames a period. */
static uint16_t cycle_word(double hz) { return ratio_word(hz * CYCLE / 44100.0); }
/* The plate's and the tine's pitch: their lowest partial at hz. */
static uint16_t plate_word(double hz) { return ratio_word(hz / METAL_HZ * METAL_RATE / 44100.0); }
static uint16_t tine_word(double hz) { return ratio_word(hz / TINE_HZ * TINE_RATE / 44100.0); }
static double midi(double n) { return 440.0 * pow(2.0, (n - 69.0) / 12.0); }

/* The filter level word for a cutoff. */
static uint16_t cutoff_word(double hz) {
  double c = 2.0 * sin(PI * fmin(hz, 20000.0) / 44100.0);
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
static int tl_of(double db) {
  int tl = (int)lround(db / 0.375);
  return tl < 0 ? 0 : tl > 255 ? 255 : tl;
}
#define LPOFF 0x20u
/* MIX: the total level, db down, and the filter's resonance (LPOFF: none). */
static uint16_t mix_word(double db, unsigned q) { return (uint16_t)(tl_of(db + SOFTER) << 8 | q); }
/* ENV_AD: D2R, D1R, AR. ENV_DR: KRS off, DL, RR. */
static uint16_t env_ad(unsigned ar, unsigned d1r, unsigned d2r) { return (uint16_t)(d2r << 11 | d1r << 6 | ar); }
static uint16_t env_dr(unsigned dl, unsigned rr) { return (uint16_t)(0x3c00u | dl << 5 | rr); }

static void add(afx_c_event_t e) {
  if (event_count == MAX_EVENTS) {
    full = true;
    return;
  }
  e.order = event_count;
  events[event_count++] = e;
}

/* Every event from here on this many ms later: the smoke is timed on its
 * own timeline, LAMP_PRE after the lamp's. */
static unsigned toff;
static void patch(unsigned ch, unsigned tick, unsigned field, uint16_t value) {
  afx_c_event_t p = {.tick = tick + toff, .opcode = AFX_OP_PATCH, .channel = (uint8_t)ch, .mask = 1u << field};
  p.fields[field] = value;
  add(p);
}

/* A free channel from tick until `until` (its keyoff plus the release). */
static unsigned channel_for(unsigned tick, unsigned until) {
  for (unsigned c = 0; c < 64; ++c) {
    if (busy[c] <= tick) {
      busy[c] = until;
      return c;
    }
  }
  fprintf(stderr, "endjinn_sound: no free channel at %u\n", tick);
  full = true;
  return 63;
}

typedef struct {
  unsigned zone;
  unsigned tick, length; /* keyoff at tick + length */
  uint16_t pitch;
  double db;
  unsigned q;
  unsigned disdl;
  int pan;
  uint16_t env_ad, cutoff; /* 0: the zone's */
  unsigned release;        /* ms the channel stays busy after keyoff */
} note_t;

/* Plays a note; returns its channel. */
static unsigned play(note_t n) {
  n.tick += toff;
  const unsigned ch = channel_for(n.tick, n.tick + n.length + (n.release ? n.release : 250u));
  afx_c_event_t e = {.tick = n.tick, .opcode = AFX_OP_NOTE, .channel = (uint8_t)ch, .setup = (uint16_t)n.zone,
                     .mask = (1u << AFX_FIELD_PITCH) | (1u << AFX_FIELD_DIRECT) | (1u << AFX_FIELD_MIX)};
  e.fields[AFX_FIELD_PITCH] = n.pitch;
  e.fields[AFX_FIELD_DIRECT] = direct_word(n.disdl ? n.disdl : 13u, n.pan);
  e.fields[AFX_FIELD_MIX] = mix_word(n.db, n.q);
  if (n.env_ad) {
    e.mask |= 1u << AFX_FIELD_ENV_AD;
    e.fields[AFX_FIELD_ENV_AD] = n.env_ad;
  }
  if (n.cutoff) {
    e.mask |= 1u << AFX_FIELD_FILTER_LEVEL1;
    e.fields[AFX_FIELD_FILTER_LEVEL1] = n.cutoff;
  }
  add(e);
  add((afx_c_event_t){.tick = n.tick + n.length, .opcode = AFX_OP_KEYOFF, .channel = (uint8_t)ch});
  return ch;
}

static double smootherstep(double u) {
  u = u < 0 ? 0 : u > 1 ? 1 : u;
  return u * u * u * (u * (u * 6 - 15) + 10);
}

/* A tick of metal: the plate, high and short. */
static void tick_metal(unsigned t, double hz, double db, int pan, unsigned d1r) {
  play((note_t){Z_BOLT, t, 40u, plate_word(hz), db, LPOFF, 11u, pan, env_ad(31u, d1r, 0u), 0, 100});
}
/* A low thump: a sine falling to hz. */
static void thump(unsigned tick, double hz, double db) {
  const unsigned ch =
      play((note_t){Z_SINE, tick, 220u, cycle_word(hz * 2.5), db, LPOFF, 14u, 0, env_ad(31u, 17u, 0u), 0, 200});
  for (unsigned t = 4; t <= 60u; t += 4u)
    patch(ch, tick + t, AFX_FIELD_PITCH, cycle_word(hz * (1.0 + 1.5 * pow(1.0 - t / 60.0, 2.0))));
}

/* ---- the lamp (the picture's timeline) ---------------------------------- */

/* The crank's turns a second at t s, as enj_splash_scene.c's lamp_hz. */
static double lamp_hz(double t) {
  if (t < 0.3 || t > 2.2) return 0.0;
  return (2.0 + 11.3 * smootherstep((t - 0.3) / 0.7)) * (1.0 - 0.85 * smootherstep((t - 1.5) / 0.6));
}
static void lamp(void) {
  play((note_t){Z_TINE, 60u, 500u, tine_word(midi(86)), 26.0, LPOFF, 11u, -3, 0, 0, 600});
  play((note_t){Z_TINE, 140u, 500u, tine_word(midi(93)), 28.0, LPOFF, 11u, 3, 0, 0, 600});
  play((note_t){Z_PLATE, 250u, 500u, plate_word(METAL_HZ * 0.8), 20.0, LPOFF, 11u, 0, 0, 0, 300});
  /* The piston, its angle integrated a millisecond at a time as the
   * picture's is a frame at a time: a chug and a tick at each top. */
  double a = 0.0;
  unsigned n = 0;
  for (unsigned ms = 0; ms < 2600u; ++ms) {
    const double before = a;
    a += lamp_hz(ms / 1000.0) / 1000.0;
    if (floor(a) > floor(before)) {
      const double u = fmin(1.0, lamp_hz(ms / 1000.0) / 13.3);
      play((note_t){Z_NOISE, ms, 40u, ratio_word(0.6), 15.0 + 4.0 * u, 10u, 11u, 5, env_ad(31u, 21u, 0u),
                    cutoff_word(900.0 + 600.0 * u), 120});
      tick_metal(ms + 8u, 1400.0 + 400.0 * u, 26.0 + 4.0 * u, n & 1 ? -4 : -2, 20u);
      ++n;
    }
  }
  /* The flywheel's whir, following the speed. */
  const unsigned ch =
      play((note_t){Z_SAW, 300u, 1900u, cycle_word(40.0), 60.0, 12u, 12u, -5, 0, cutoff_word(500.0), 120});
  for (unsigned t = 308u; t < 2200u; t += 8u) {
    const double hz = lamp_hz(t / 1000.0);
    patch(ch, t, AFX_FIELD_PITCH, cycle_word(30.0 + 9.0 * hz));
    patch(ch, t, AFX_FIELD_MIX, mix_word(34.0 - 0.6 * hz + 30.0 * smootherstep((t - 1900.0) / 300.0), 12u));
  }
}

/* ---- the smoke (its own timeline) --------------------------------------- */

/* Noise through a resonant low-pass, its cutoff, level and place following
 * functions of u in [0, 1] over the note. */
typedef struct {
  double (*cut)(double u), (*db)(double u), (*pan)(double u);
} sweep_t;
static void swept_noise(unsigned at, unsigned len, double ratio, unsigned q, unsigned disdl, sweep_t f,
                        unsigned step) {
  const unsigned ch = play((note_t){Z_NOISE, at, len, ratio_word(ratio), 70.0, q, disdl, (int)lround(f.pan(0)),
                                    env_ad(31u, 0u, 0u), cutoff_word(f.cut(0)), 200});
  for (unsigned t = step; t < len; t += step) {
    const double u = (double)t / len;
    patch(ch, at + t, AFX_FIELD_FILTER_LEVEL1, cutoff_word(f.cut(u)));
    patch(ch, at + t, AFX_FIELD_MIX, mix_word(f.db(u), q));
    patch(ch, at + t, AFX_FIELD_DIRECT, direct_word(disdl, (int)lround(f.pan(u))));
  }
}
/* The swirl, 0.6 to 2.0 s: circling faster as it gathers, climbing. */
static double swirl_phase(double u) { return 2 * PI * (0.7 * u * 1.4 + 1.6 * u * u * 1.4); }
static double swirl1_cut(double u) { return 500.0 + 1700.0 * u * u + 350.0 * sin(swirl_phase(u)); }
static double swirl2_cut(double u) { return 800.0 + 2200.0 * u * u + 450.0 * sin(swirl_phase(u) + 2.1); }
static double swirl_db(double u) {
  return 26.0 - 8.0 * u + 30.0 * (1.0 - smootherstep(u / 0.25)) + 30.0 * smootherstep((u - 0.94) / 0.06);
}
static double swirl1_pan(double u) { return 11.0 * sin(swirl_phase(u)); }
static double swirl2_pan(double u) { return -11.0 * sin(swirl_phase(u) + 1.0); }
/* The pull into the logo, 1.55 to 1.99 s. */
static double pull_cut(double u) { return 1200.0 * pow(7.0, u * u); }
static double pull_db(double u) { return 18.0 + 40.0 * pow(1.0 - u, 2.2); }
static double centre(double u) {
  (void)u;
  return 0.0;
}
/* The low air under it all. */
static double low_cut(double u) { return 160.0 + 120.0 * smootherstep(u / 0.45); }
static double low_db(double u) {
  return 21.0 + 40.0 * (1.0 - smootherstep(u / 0.15)) + 40.0 * smootherstep((u - 0.8) / 0.2);
}

static void smoke(void) {
  swept_noise(0u, 4300u, 0.25, 10u, 12u, (sweep_t){low_cut, low_db, centre}, 32u);
  /* A deep D, swelling into the logo, so the hall rings. */
  {
    const unsigned ch = play((note_t){Z_SINE, 300u, 4000u, cycle_word(midi(26)), 70.0, LPOFF, 12u, 0, 0, 0, 500});
    for (unsigned t = 32; t < 4000u; t += 32u)
      patch(ch, 300u + t, AFX_FIELD_MIX,
            mix_word(20.0 + 40.0 * (1.0 - smootherstep(t / 1700.0)) + 40.0 * smootherstep((t - 3400.0) / 600.0),
                     LPOFF));
  }
  swept_noise(600u, 1400u, 1.0, 22u, 11u, (sweep_t){swirl1_cut, swirl_db, swirl1_pan}, 12u);
  swept_noise(650u, 1350u, 1.0, 22u, 11u, (sweep_t){swirl2_cut, swirl_db, swirl2_pan}, 12u);
  swept_noise(1550u, 440u, 1.0, 6u, 12u, (sweep_t){pull_cut, pull_db, centre}, 8u);
  /* 2.0: it lands: a boom, a low whump, a soft gong and a shimmer of glints
   * on D's harmonics. */
  thump(2000u, 40.0, 17.0);
  play((note_t){Z_NOISE, 2000u, 300u, ratio_word(0.5), 20.0, 8u, 12u, 0, env_ad(31u, 17u, 0u), cutoff_word(400.0),
                200});
  play((note_t){Z_PLATE, 2005u, 1600u, plate_word(73.4), 27.0, LPOFF, 12u, 0, 0, 0, 900});
  static const double glint[] = {86, 93, 98, 102, 105, 98, 93, 105, 102, 98};
  for (unsigned k = 0; k < sizeof(glint) / sizeof(glint[0]); ++k)
    play((note_t){Z_TINE, 2030u + 45u * k + (unsigned)lround(15.0 * jitter()), 300u, tine_word(midi(glint[k])),
                  32.0 + 1.2 * k, LPOFF, 10u, (int)lround(10.0 * jitter()), 0, 0, 500});
  /* The smoke lifting off, 2.05 to 3.4 s: a deep breath of air rising, and
   * a low gong bowed into life under it, both washing out in the hall. */
  {
    const unsigned at = 2050u, len = 1350u;
    const unsigned ch =
        play((note_t){Z_AIR, at, len, ratio_word(0.5), 70.0, 12u, 9u, 0, 0, cutoff_word(180.0), 1200});
    for (unsigned t = 16; t < len; t += 16u) {
      const double u = (double)t / len;
      patch(ch, at + t, AFX_FIELD_FILTER_LEVEL1, cutoff_word(180.0 + 900.0 * u * u));
      patch(ch, at + t, AFX_FIELD_MIX,
            mix_word(10.0 + 40.0 * (1.0 - smootherstep(u / 0.2)) + 30.0 * smootherstep((u - 0.55) / 0.45), 12u));
      patch(ch, at + t, AFX_FIELD_DIRECT, direct_word(9u, (int)lround(5.0 * sin(2 * PI * 0.8 * u))));
    }
    static const double gong[2] = {73.42, 110.0};
    for (unsigned k = 0; k < 2; ++k) {
      const unsigned g = play(
          (note_t){Z_GONG, at + 20u * k, 1500u, plate_word(gong[k]), 70.0, LPOFF, 8u, k ? 4 : -4, 0, 0, 1500});
      for (unsigned t = 16; t < 400u; t += 16u)
        patch(g, at + 20u * k + t, AFX_FIELD_MIX,
              mix_word((k ? 12.0 : 7.0) + 40.0 * (1.0 - smootherstep(t / 400.0)), LPOFF));
    }
  }
  /* The eyes open: a glint sweeping up. */
  {
    const unsigned ch = play((note_t){Z_SINE, 2500u, 140u, cycle_word(2000.0), 33.0, LPOFF, 10u, -4, 0, 0, 80});
    for (unsigned t = 6; t < 140u; t += 6u) {
      const double u = t / 140.0;
      patch(ch, 2500u + t, AFX_FIELD_PITCH, cycle_word(2000.0 * pow(3.0, u)));
      patch(ch, 2500u + t, AFX_FIELD_MIX, mix_word(30.0 + 20.0 * u * u, LPOFF));
    }
    play((note_t){Z_TINE, 2560u, 300u, tine_word(midi(98)), 24.0, LPOFF, 10u, 4, 0, 0, 500});
  }
  /* The blink: the lids click shut and open. */
  play((note_t){Z_BOLT, 3450u, 30u, plate_word(2400.0), 28.0, LPOFF, 10u, -2, env_ad(31u, 25u, 0u), 0, 60});
  play((note_t){Z_BOLT, 3540u, 30u, plate_word(3000.0), 30.0, LPOFF, 10u, 2, env_ad(31u, 25u, 0u), 0, 60});
  /* The tail's pixels shot out as sparks from 2.0 s, 70 ms apart, each
   * ticking into its place. */
  for (unsigned p = 0; p < 5; ++p) {
    play((note_t){Z_NOISE, 2000u + 70u * p, 40u, ratio_word(1.0), 26.0, 4u, 10u, 6 + (int)p, env_ad(31u, 22u, 0u),
                  cutoff_word(5000.0), 100});
    tick_metal(2290u + 70u * p, 1800.0 + 160.0 * p, 30.0, 7 + (int)p, 18u);
  }
}

/* ---- samples ------------------------------------------------------------ */

static void put16(uint8_t *pcm, unsigned i, double v) {
  long s = lround(v);
  s = s > 32767 ? 32767 : s < -32768 ? -32768 : s;
  pcm[2 * i] = (uint8_t)s;
  pcm[2 * i + 1] = (uint8_t)((uint16_t)s >> 8);
}
static void saw_cycle(uint8_t *pcm) {
  double w[CYCLE], peak = 0;
  for (unsigned i = 0; i < CYCLE; ++i) {
    double x = 0;
    for (int n = 1; n <= 24; ++n) x += sin(2 * PI * n * i / CYCLE) / n;
    w[i] = x;
    peak = fmax(peak, fabs(x));
  }
  for (unsigned i = 0; i < CYCLE; ++i) put16(pcm, i, w[i] / peak * 26000.0);
}
static void sine_cycle(uint8_t *pcm) {
  for (unsigned i = 0; i < CYCLE; ++i) put16(pcm, i, 30000.0 * sin(2 * PI * i / CYCLE));
}
static void noise_loop(uint8_t *pcm) {
  for (unsigned i = 0; i < NOISE_FRAMES; ++i) pcm[i] = (uint8_t)(int8_t)lround(110.0 * jitter());
}
/* A plate struck once: partials at a plate's inharmonic ratios, each a
 * slightly detuned pair so it beats, the higher ones dying sooner, after a
 * click of noise. */
static int plate(uint8_t *pcm) {
  static const double ratios[] = {1.000, 1.594, 2.136, 2.296, 2.653, 2.918, 3.156, 3.501, 4.060,
                                  4.670, 5.190, 5.980, 6.740, 7.440, 8.330, 10.21, 12.73, 15.31, 19.07, 23.62};
  double *w = calloc(METAL_FRAMES, sizeof(double)), peak = 0;
  if (!w) return 1;
  for (unsigned m = 0; m < sizeof(ratios) / sizeof(ratios[0]); ++m) {
    const double f = METAL_HZ * ratios[m];
    if (f > METAL_RATE * 0.45) break;
    const double amp = (0.8 + 0.4 * jitter()) / sqrt(1.0 + m), tau = (m < 15 ? 0.55 : 0.05) / pow(ratios[m], 0.6);
    const double detune = 1.0 + (0.002 + 0.002 * fabs(jitter())), phase = PI * jitter();
    for (unsigned i = 0; i < METAL_FRAMES; ++i) {
      const double t = (double)i / METAL_RATE, e = exp(-t / tau);
      if (e < 1e-4) break;
      w[i] += amp * e * (sin(2 * PI * f * t + phase) + 0.7 * sin(2 * PI * f * detune * t - phase));
    }
  }
  for (unsigned i = 0; i < METAL_FRAMES; ++i) {
    w[i] += 1.6 * jitter() * exp(-(double)i / METAL_RATE / 0.0015);
    if (i > METAL_FRAMES - 400u) w[i] *= (METAL_FRAMES - i) / 400.0;
    peak = fmax(peak, fabs(w[i]));
  }
  for (unsigned i = 0; i < METAL_FRAMES; ++i) put16(pcm, i, w[i] / peak * 29000.0);
  free(w);
  return 0;
}
/* A music box tine: a cantilever's modes, the upper ones short, a click. */
static int tine(uint8_t *pcm) {
  static const double ratios[3] = {1.0, 6.27, 17.55}, amps[3] = {1.0, 0.35, 0.15}, taus[3] = {0.55, 0.06, 0.015};
  double *w = calloc(TINE_FRAMES, sizeof(double)), peak = 0;
  if (!w) return 1;
  for (unsigned m = 0; m < 3; ++m) {
    const double f = TINE_HZ * ratios[m];
    if (f > TINE_RATE * 0.45) continue;
    for (unsigned i = 0; i < TINE_FRAMES; ++i) {
      const double t = (double)i / TINE_RATE;
      w[i] += amps[m] * exp(-t / taus[m]) * sin(2 * PI * f * t);
    }
  }
  for (unsigned i = 0; i < TINE_FRAMES; ++i) {
    w[i] += 0.5 * jitter() * exp(-(double)i / TINE_RATE / 0.001);
    if (i > TINE_FRAMES - 500u) w[i] *= (TINE_FRAMES - i) / 500.0;
    peak = fmax(peak, fabs(w[i]));
  }
  for (unsigned i = 0; i < TINE_FRAMES; ++i) put16(pcm, i, w[i] / peak * 29000.0);
  free(w);
  return 0;
}

int main(int argc, char **argv) {
  if (argc != 3) {
    fprintf(stderr, "usage: %s out.afb out.afx\n", argv[0]);
    return 2;
  }
  static uint8_t saw[CYCLE * 2], sine[CYCLE * 2], noise[NOISE_FRAMES], metal[METAL_FRAMES * 2], box[TINE_FRAMES * 2];
  /* The samples' noise from one seed, in this order. The 100 draws between
   * the plate and the tine were a harp string's in the sounds this one was
   * chosen from; skipping them keeps the tine as it was heard. */
  seed = 0x73616d70u; /* "samp" */
  saw_cycle(saw);
  sine_cycle(sine);
  noise_loop(noise);
  if (plate(metal)) return 1;
  for (int k = 0; k < 100; ++k) (void)jitter();
  if (tine(box)) return 1;

  const uint32_t envm = (1u << AFX_FIELD_ENV_AD) | (1u << AFX_FIELD_ENV_DR);
  const uint32_t filtm = (1u << AFX_FIELD_FILTER_LEVEL0) | (1u << AFX_FIELD_FILTER_LEVEL1) |
                         (1u << AFX_FIELD_FILTER_LEVEL2) | (1u << AFX_FIELD_FILTER_LEVEL3) |
                         (1u << AFX_FIELD_FILTER_LEVEL4) | (1u << AFX_FIELD_FILTER_AD) | (1u << AFX_FIELD_FILTER_DR);
  const afx_c_sample_t s_saw = {saw, sizeof(saw), CYCLE, AFX_PCM16, 69, 1, 0, CYCLE - 1, 0, 44100};
  const afx_c_sample_t s_sine = {sine, sizeof(sine), CYCLE, AFX_PCM16, 69, 1, 0, CYCLE - 1, 0, 44100};
  const afx_c_sample_t s_noise = {noise, sizeof(noise), NOISE_FRAMES, AFX_PCM8, 69, 1, 0, NOISE_FRAMES - 1, 0, 44100};
  const afx_c_sample_t s_metal = {metal, sizeof(metal), METAL_FRAMES, AFX_PCM16, 57, 0, 0, METAL_FRAMES - 1, 0,
                                  METAL_RATE};
  const afx_c_sample_t s_tine = {box, sizeof(box), TINE_FRAMES, AFX_PCM16, 81, 0, 0, TINE_FRAMES - 1, 0, TINE_RATE};
  /* dsp_send: the send level in the high nibble, the DSP input in the low:
   * 0 the room (MIXS0), 1 the combs (MIXS1). */
  afx_c_zone_t z[Z_COUNT] = {
      [Z_SAW] = {.sample = s_saw, .key_max = 127, .velocity_max = 127, .dsp_send = 0xa0, .setup_mask = envm | filtm},
      [Z_SINE] = {.sample = s_sine, .key_max = 127, .velocity_max = 127, .dsp_send = 0x90, .setup_mask = envm},
      [Z_NOISE] = {.sample = s_noise, .key_max = 127, .velocity_max = 127, .dsp_send = 0xa0,
                   .setup_mask = envm | filtm},
      [Z_PLATE] = {.sample = s_metal, .key_max = 127, .velocity_max = 127, .dsp_send = 0xc1, .setup_mask = envm},
      [Z_BOLT] = {.sample = s_metal, .key_max = 127, .velocity_max = 127, .dsp_send = 0xa0, .setup_mask = envm},
      [Z_TINE] = {.sample = s_tine, .key_max = 127, .velocity_max = 127, .dsp_send = 0xb1, .setup_mask = envm},
      [Z_GONG] = {.sample = s_metal, .key_max = 127, .velocity_max = 127, .dsp_send = 0xf0, .setup_mask = envm},
      [Z_AIR] = {.sample = s_noise, .key_max = 127, .velocity_max = 127, .dsp_send = 0xf0, .setup_mask = envm | filtm},
  };
  /* The filtered zones: the filter at its level 1 from the start (FAR 31),
   * so that notes set it directly. */
  static const unsigned filtered[] = {Z_SAW, Z_NOISE, Z_AIR};
  for (unsigned k = 0; k < sizeof(filtered) / sizeof(filtered[0]); ++k) {
    const unsigned f = filtered[k];
    for (unsigned i = 0; i < 5; ++i)
      z[f].setup[AFX_FIELD_FILTER_LEVEL0 + i] = cutoff_word(f == Z_NOISE ? 4000.0 : 900.0);
    z[f].setup[AFX_FIELD_FILTER_AD] = 31u << 8 | 0u;
    z[f].setup[AFX_FIELD_FILTER_DR] = 0u << 8 | 31u;
  }
  z[Z_SAW].setup[AFX_FIELD_ENV_AD] = env_ad(31u, 0u, 0u);
  z[Z_SAW].setup[AFX_FIELD_ENV_DR] = env_dr(0u, 16u);
  z[Z_SINE].setup[AFX_FIELD_ENV_AD] = env_ad(31u, 0u, 0u);
  z[Z_SINE].setup[AFX_FIELD_ENV_DR] = env_dr(31u, 18u);
  z[Z_NOISE].setup[AFX_FIELD_ENV_AD] = env_ad(31u, 20u, 0u);
  z[Z_NOISE].setup[AFX_FIELD_ENV_DR] = env_dr(31u, 20u);
  z[Z_PLATE].setup[AFX_FIELD_ENV_AD] = env_ad(31u, 0u, 0u);
  z[Z_PLATE].setup[AFX_FIELD_ENV_DR] = env_dr(0u, 14u);
  z[Z_BOLT].setup[AFX_FIELD_ENV_AD] = env_ad(31u, 0u, 0u);
  z[Z_BOLT].setup[AFX_FIELD_ENV_DR] = env_dr(31u, 22u);
  z[Z_TINE].setup[AFX_FIELD_ENV_AD] = env_ad(31u, 0u, 0u);
  z[Z_TINE].setup[AFX_FIELD_ENV_DR] = env_dr(0u, 12u);
  z[Z_GONG].setup[AFX_FIELD_ENV_AD] = env_ad(31u, 0u, 0u);
  z[Z_GONG].setup[AFX_FIELD_ENV_DR] = env_dr(0u, 8u);
  z[Z_AIR].setup[AFX_FIELD_ENV_AD] = env_ad(31u, 0u, 0u);
  z[Z_AIR].setup[AFX_FIELD_ENV_DR] = env_dr(0u, 10u);

  /* The events' own jitter, from a seed of its own. */
  seed = 0x656e446au; /* "enDj" */
  lamp();
  toff = LAMP_PRE;
  smoke();
  toff = 0;
  if (full) {
    fprintf(stderr, "endjinn_sound: out of events or channels\n");
    return 1;
  }
  afx_c_output_t out = {0};
  if (afx_c_compile_events(events, event_count, END_TICK, TICK_RATE, z, Z_COUNT, &out)) {
    fprintf(stderr, "endjinn_sound: the flow did not compile\n");
    return 1;
  }
  FILE *afb = fopen(argv[1], "wb"), *afx = fopen(argv[2], "wb");
  int ok = afb && afx && fwrite(out.afb, 1, out.afb_bytes, afb) == out.afb_bytes &&
           fwrite(out.afx, 1, out.afx_bytes, afx) == out.afx_bytes;
  if (afb) ok &= fclose(afb) == 0;
  if (afx) ok &= fclose(afx) == 0;
  if (!ok) {
    fprintf(stderr, "endjinn_sound: cannot write the output\n");
    return 1;
  }
  printf("endjinn_sound: %u events, bank %u bytes, flow %u bytes\n", event_count, out.afb_bytes, out.afx_bytes);
  afx_c_output_free(&out);
  return 0;
}
