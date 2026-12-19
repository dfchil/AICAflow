/* The splashes' DSP program: a small room and three damped feedback combs
 * that ring at chosen pitches. AICAflow's splash tunes them to its chord,
 * enDjinn's to its steel plate's lowest partials. Internal to the library. */
#ifndef SPLASH_DSP_H
#define SPLASH_DSP_H

#include <aicaflow/dsp.h>

#include <stdint.h>

#define SPLASH_RESONATORS 3

typedef struct {
  /* afx_dsp_program_room's feedback and damping, and how loud the room's
   * own combs come out. */
  uint16_t room_feedback, room_damping;
  double room_wet;
  /* Each comb's pitch, and how much of it goes left and right. */
  double hz[SPLASH_RESONATORS], left[SPLASH_RESONATORS], right[SPLASH_RESONATORS];
  /* The one-pole low-pass in each comb's loop: 1 lets everything through,
   * less darkens each pass. */
  double damp;
  /* How long a comb rings, to -60 dB, at low frequencies. */
  double ring_seconds;
  /* The combs' input gain, and how much of them feeds the room. */
  double input, to_room;
} splash_resonators_t;

/* Writes the program: the room on MIXS0, the combs on MIXS1, both to the
 * outputs. Returns AFX_OK or the first error. */
int splash_resonator_room(afx_dsp_program_t *p, const splash_resonators_t *r);

#endif
