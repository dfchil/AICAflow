#include "splash_audio.h"
#include "splash_assets.h"

#include <aicaflow/bank.h>
#include <aicaflow/dsp.h>
#include <aicaflow/host.h>

#include <math.h>
#include <stdbool.h>

static afx_bank_t bank;
static afx_asset_t flow;
static afx_instance_t instance;
static bool scene_installed;
/* The firmware has reported the instance running: until then its status is
 * still AFX_FREE, which does not mean it has ended. */
static bool seen_running;

/* Coefficients are Q15 with the low three bits clear. */
static int16_t q15(double value) {
  long v = lround(value * 4096.0) * 8;
  return (int16_t)(v > 32760 ? 32760 : v < -32768 ? -32768 : v);
}

static int step(afx_dsp_program_t *p, uint8_t index, afx_dsp_step_t s, double coefficient) {
  s.ysel = AFX_DSP_Y_COEF;
  int result = afx_dsp_program_step(p, index, &s);
  return result ? result : afx_dsp_program_coefficient(p, index, q15(coefficient));
}

/* The resonators: three damped feedback combs, each a delay line whose
 * length is one period of a chord tone (F2, C3, A3), so what reaches them
 * rings on at that pitch and its harmonics, darkening as the one-pole
 * low-pass in the loop takes the top off every pass. Per sample, for each
 * comb:
 *
 *   z = g d y[n - N] + (1 - d) z      (z is the filtered, scaled echo)
 *   y[n] = pulse + z
 *
 * The loop's gain at low frequencies is g, set per comb for about two and a
 * half seconds' ring; the filter adds (1 - d) / d samples of delay, so N is
 * one period less that. They take MIXS1, where the flow sends the pulse and,
 * softly, the landing chord, whose notes are their tunings, and feed a small
 * room on MIXS0, so they ring in the same room as the rest. */
#define RES_COUNT 3
#define RES_DAMP 0.35
#define RES_RING_SECONDS 2.5
#define RES_INPUT 1.0
#define RES_TO_ROOM 0.3
static const double res_hz[RES_COUNT] = {87.307, 130.813, 220.0};
/* Left and right weights: F2 in the middle, C3 left, A3 right. A short pulse
 * puts the same energy into each harmonic, so the higher combs, with fewer and
 * stronger harmonics below the damping, are turned down to match. */
static const double res_left[RES_COUNT] = {0.80, 0.85, 0.15};
static const double res_right[RES_COUNT] = {0.80, 0.35, 0.40};

/* The program's map:
 *   0-71    afx_dsp_program_room(small): two allpasses and four combs, input
 *           patched to TEMP41: MIXS0 plus the resonators, one sample late;
 *   72-81   the room's own output, cleared;
 *   82-105  the three resonators, 8 steps each: z in TEMP20/24/28, MEMS10-12,
 *           MADRS12-17 (MASA is five bits: the room has 0-11), delay
 *           ring from word 49152, after the room's;
 *   106-110 TEMP40 = MIXS0 + RES_TO_ROOM * (z0 + z1 + z2);
 *   110-124 left and right: room combs (TEMP100-112) plus resonators. */
#define ROOM_FEEDBACK 25600
#define ROOM_DAMPING 12000
#define ROOM_WET 1.25
#define T_IN 40
#define T_Z(k) (20 + 4 * (k))
static int resonator_room(afx_dsp_program_t *p) {
  int r = afx_dsp_program_room(p, ROOM_FEEDBACK, ROOM_DAMPING, false, 256, false);
  /* The first allpass reads the mixed input from TEMP. Its coefficients stay. */
  if (!r) r = afx_dsp_program_step(p, 5, &(afx_dsp_step_t){.tra = T_IN + 1, .bsel = 1, .ysel = AFX_DSP_Y_COEF});
  if (!r) r = afx_dsp_program_step(p, 6, &(afx_dsp_step_t){.tra = T_IN + 1, .zero = 1, .twt = 1, .twa = 80,
                                                           .ysel = AFX_DSP_Y_COEF});
  for (uint8_t i = 72; !r && i < 82; ++i) r = step(p, i, (afx_dsp_step_t){.zero = 1}, 0.0);
  for (uint8_t k = 0; !r && k < RES_COUNT; ++k) {
    const uint8_t b = (uint8_t)(82 + 8 * k), mems = (uint8_t)(10 + k), z = (uint8_t)T_Z(k);
    const double samples = 44100.0 / res_hz[k] - (1.0 - RES_DAMP) / RES_DAMP;
    const uint16_t length = (uint16_t)lround(samples), base = (uint16_t)(49152u + 2048u * k);
    const double g = exp(-6.9078 * (length + (1.0 - RES_DAMP) / RES_DAMP) / (44100.0 * RES_RING_SECONDS));
    r = step(p, b + 1, (afx_dsp_step_t){.mrd = 1, .masa = (uint8_t)(12 + 2 * k), .zero = 1}, 0.0);
    if (!r) r = step(p, b + 3, (afx_dsp_step_t){.iwt = 1, .iwa = mems, .zero = 1}, 0.0);
    if (!r) r = step(p, b + 4, (afx_dsp_step_t){.ira = mems, .xsel = 1, .zero = 1}, g * RES_DAMP);
    if (!r) r = step(p, b + 5, (afx_dsp_step_t){.tra = (uint8_t)(z + 1), .bsel = 1}, 1.0 - RES_DAMP);
    if (!r) r = step(p, b + 6, (afx_dsp_step_t){.ira = AFX_DSP_INPUT_MIXS1, .xsel = 1, .bsel = 1,
                                                 .twt = 1, .twa = z}, RES_INPUT);
    if (!r) r = step(p, b + 7, (afx_dsp_step_t){.mwt = 1, .masa = (uint8_t)(13 + 2 * k), .zero = 1}, 0.0);
    if (!r) r = afx_dsp_program_address(p, (uint8_t)(12 + 2 * k), (uint16_t)(base + length));
    if (!r) r = afx_dsp_program_address(p, (uint8_t)(13 + 2 * k), base);
  }
  if (!r) r = step(p, 106, (afx_dsp_step_t){.ira = AFX_DSP_INPUT_MIXS0, .xsel = 1, .zero = 1}, 1.0);
  for (uint8_t k = 0; !r && k < RES_COUNT; ++k)
    r = step(p, (uint8_t)(107 + k), (afx_dsp_step_t){.tra = (uint8_t)T_Z(k), .bsel = 1}, RES_TO_ROOM);
  /* Each side: the room's four combs, alternating 1/4 and 1/8 as the room
   * prefab weights them, then the resonators; the side's first step also
   * writes what came before it. */
  for (uint8_t side = 0; !r && side < 2; ++side) {
    const uint8_t b = (uint8_t)(110 + 7 * side);
    for (uint8_t i = 0; !r && i < 4; ++i) {
      afx_dsp_step_t s = {.tra = (uint8_t)(100 + 4 * i), .zero = i == 0, .bsel = i != 0};
      if (i == 0) {
        s.twt = side == 0;
        s.twa = T_IN;
        s.ewt = side == 1;
        s.ewa = 0;
      }
      r = step(p, (uint8_t)(b + i), s, (i % 2 == side ? 0.25 : 0.125) * ROOM_WET);
    }
    for (uint8_t k = 0; !r && k < RES_COUNT; ++k)
      r = step(p, (uint8_t)(b + 4 + k), (afx_dsp_step_t){.tra = (uint8_t)T_Z(k), .bsel = 1},
               side ? res_right[k] : res_left[k]);
  }
  if (!r) r = step(p, 124, (afx_dsp_step_t){.ewt = 1, .ewa = 1, .zero = 1}, 0.0);
  return r;
}

/* AICAflow is already running: the program started it. The scene goes in
 * first, so its delay ring does not split the asset arena. */
int splash_audio_load(void) {
  afx_dsp_program_t program;
  bank = (afx_bank_t){0};
  flow = 0;
  instance = 0;
  seen_running = false;
  int result = resonator_room(&program);
  if (!result) {
    result = afx_dsp_scene_program(&program, sizeof(program));
  }
  scene_installed = result == AFX_OK;
  if (!result) {
    result = afx_bank_load_memory(&bank, splash_bank, splash_bank_bytes);
  }
  if (!result) {
    result = afx_bank_flow_upload(&bank, splash_flow, splash_flow_bytes, &flow);
  }
  return result;
}

int splash_audio_start(void) { return afx_instance_activate(flow, &instance); }

/* Polled rather than through the end callback, which belongs to the program. */
bool splash_audio_ended(void) {
  afx_instance_status_t status;
  if (!instance) {
    return true;
  }
  if (afx_instance_status(instance, &status) != AFX_OK) {
    return true; /* recycled: it ended */
  }
  const uint32_t state = status.state;
  if (state == AFX_FREE) {
    return seen_running;
  }
  seen_running = true;
  return state == AFX_DONE || state == AFX_ERROR;
}

/* A loop's gain for a ring of `seconds` (60 dB down), its delay in samples. */
static int16_t ring_gain(float samples, float seconds, float scale) {
  const float g = seconds > 0.0f ? expf(-6.9078f * samples / (44100.0f * seconds)) : 0.0f;
  return (int16_t)(lroundf(g * scale * 4096.0f) * 8);
}

/* Damps every loop, the resonators' and the room's combs', to ring for
 * `seconds`: one coefficient each, written once, and the DSP rings out by
 * itself. The steps are resonator_room's (82 + 8k + 4) and the small room's
 * in afx_dsp_program_room (24 + 12i + 7, with these comb lengths). */
static int damp_rings(float seconds) {
  static const float res_period[RES_COUNT] = {44100.0f / 87.307f, 44100.0f / 130.813f, 44100.0f / 220.0f};
  static const float room_length[4] = {1153.0f, 1429.0f, 1777.0f, 2089.0f};
  int result = AFX_OK;
  for (uint8_t k = 0; !result && k < RES_COUNT; ++k) {
    result = afx_dsp_scene_coefficient((uint8_t)(82 + 8 * k + 4), ring_gain(res_period[k], seconds, (float)RES_DAMP));
  }
  for (uint8_t i = 0; !result && i < 4; ++i) {
    result = afx_dsp_scene_coefficient((uint8_t)(24 + 12 * i + 7), ring_gain(room_length[i], seconds, 1.0f));
  }
  return result;
}

int splash_audio_fade(uint32_t ticks, float ring_seconds) {
  int result = scene_installed ? damp_rings(ring_seconds) : AFX_OK;
  if (!result && instance) {
    result = afx_instance_gain_ramp(instance, 0, ticks);
  }
  return result;
}

/* A flow or bank still in use is freed once its instance is recycled. */
void splash_audio_unload(void) {
  if (instance && !splash_audio_ended()) {
    (void)afx_instance_stop(instance);
  }
  if (flow) {
    (void)afx_asset_release(flow);
  }
  /* A stopped flow retains the bank until its instance is recycled: released,
   * the bank goes with the flow. */
  if (bank.asset) {
    (void)afx_asset_release(bank.asset);
  }
  bank = (afx_bank_t){0};
  if (scene_installed) {
    (void)afx_dsp_scene_disable();
  }
  instance = 0;
  flow = 0;
  scene_installed = false;
}
