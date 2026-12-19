/* The splashes' DSP program: a small room and three damped feedback combs
 * that ring at chosen pitches (afx_splash_resonators_t). AICAflow's splash
 * tunes them to its chord. Internal to the library. */
#ifndef SPLASH_DSP_H
#define SPLASH_DSP_H

#include <aicaflow/dsp.h>
#include <aicaflow/splash_sound.h>

#include <stdint.h>

/* Writes the program: the room on MIXS0, the combs on MIXS1, both to the
 * outputs. Returns AFX_OK or the first error. */
int splash_resonator_room(afx_dsp_program_t *p, const afx_splash_resonators_t *r);

#endif
