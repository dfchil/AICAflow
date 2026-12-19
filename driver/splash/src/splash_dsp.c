#include "splash_dsp.h"

#include <math.h>
#include <stdbool.h>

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
 * length is one period of its pitch, so what reaches them rings on at that
 * pitch and its harmonics, darkening as the one-pole low-pass in the loop
 * takes the top off every pass. Per sample, for each comb:
 *
 *   z = g d y[n - N] + (1 - d) z      (z is the filtered, scaled echo)
 *   y[n] = pulse + z
 *
 * The loop's gain at low frequencies is g, set per comb for ring_seconds
 * of ring; the filter adds (1 - d) / d samples of delay, so N is
 * one period less that. They take MIXS1 and feed a small room on MIXS0, so
 * they ring in the same room as the rest. */

/* The program's map:
 *   0-71    afx_dsp_program_room(small): two allpasses and four combs, input
 *           patched to TEMP41: MIXS0 plus the resonators, one sample late;
 *   72-81   the room's own output, cleared;
 *   82-105  the three resonators, 8 steps each: z in TEMP20/24/28, MEMS10-12,
 *           MADRS12-17 (MASA is five bits: the room has 0-11), delay
 *           ring from word 49152, after the room's;
 *   106-110 TEMP40 = MIXS0 + res->to_room * (z0 + z1 + z2);
 *   110-124 left and right: room combs (TEMP100-112) plus resonators. */
#define T_IN 40
#define T_Z(k) (20 + 4 * (k))
int splash_resonator_room(afx_dsp_program_t *p, const afx_splash_resonators_t *res) {
  int r = afx_dsp_program_room(p, res->room_feedback, res->room_damping, false, 256, false);
  /* The first allpass reads the mixed input from TEMP. Its coefficients stay. */
  if (!r) r = afx_dsp_program_step(p, 5, &(afx_dsp_step_t){.tra = T_IN + 1, .bsel = 1, .ysel = AFX_DSP_Y_COEF});
  if (!r) r = afx_dsp_program_step(p, 6, &(afx_dsp_step_t){.tra = T_IN + 1, .zero = 1, .twt = 1, .twa = 80,
                                                           .ysel = AFX_DSP_Y_COEF});
  for (uint8_t i = 72; !r && i < 82; ++i) r = step(p, i, (afx_dsp_step_t){.zero = 1}, 0.0);
  for (uint8_t k = 0; !r && k < AFX_SPLASH_RESONATORS; ++k) {
    const uint8_t b = (uint8_t)(82 + 8 * k), mems = (uint8_t)(10 + k), z = (uint8_t)T_Z(k);
    const double samples = 44100.0 / res->hz[k] - (1.0 - res->damp) / res->damp;
    const uint16_t length = (uint16_t)lround(samples), base = (uint16_t)(49152u + 2048u * k);
    const double g = exp(-6.9078 * (length + (1.0 - res->damp) / res->damp) / (44100.0 * res->ring_seconds));
    r = step(p, b + 1, (afx_dsp_step_t){.mrd = 1, .masa = (uint8_t)(12 + 2 * k), .zero = 1}, 0.0);
    if (!r) r = step(p, b + 3, (afx_dsp_step_t){.iwt = 1, .iwa = mems, .zero = 1}, 0.0);
    if (!r) r = step(p, b + 4, (afx_dsp_step_t){.ira = mems, .xsel = 1, .zero = 1}, g * res->damp);
    if (!r) r = step(p, b + 5, (afx_dsp_step_t){.tra = (uint8_t)(z + 1), .bsel = 1}, 1.0 - res->damp);
    if (!r) r = step(p, b + 6, (afx_dsp_step_t){.ira = AFX_DSP_INPUT_MIXS1, .xsel = 1, .bsel = 1,
                                                 .twt = 1, .twa = z}, res->input);
    if (!r) r = step(p, b + 7, (afx_dsp_step_t){.mwt = 1, .masa = (uint8_t)(13 + 2 * k), .zero = 1}, 0.0);
    if (!r) r = afx_dsp_program_address(p, (uint8_t)(12 + 2 * k), (uint16_t)(base + length));
    if (!r) r = afx_dsp_program_address(p, (uint8_t)(13 + 2 * k), base);
  }
  if (!r) r = step(p, 106, (afx_dsp_step_t){.ira = AFX_DSP_INPUT_MIXS0, .xsel = 1, .zero = 1}, 1.0);
  for (uint8_t k = 0; !r && k < AFX_SPLASH_RESONATORS; ++k)
    r = step(p, (uint8_t)(107 + k), (afx_dsp_step_t){.tra = (uint8_t)T_Z(k), .bsel = 1}, res->to_room);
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
      r = step(p, (uint8_t)(b + i), s, (i % 2 == side ? 0.25 : 0.125) * res->room_wet);
    }
    for (uint8_t k = 0; !r && k < AFX_SPLASH_RESONATORS; ++k)
      r = step(p, (uint8_t)(b + 4 + k), (afx_dsp_step_t){.tra = (uint8_t)T_Z(k), .bsel = 1},
               side ? res->right[k] : res->left[k]);
  }
  if (!r) r = step(p, 124, (afx_dsp_step_t){.ewt = 1, .ewa = 1, .zero = 1}, 0.0);
  return r;
}

