/* The splashes' sound player: a generated bank and flow, played once
 * through a DSP program of a room and three resonators. Only one splash
 * plays at a time. Internal to the library. */
#ifndef SPLASH_AUDIO_H
#define SPLASH_AUDIO_H

#include <stdbool.h>
#include <stdint.h>

#include "splash_dsp.h"

typedef struct {
  const uint8_t *bank;
  uint32_t bank_bytes;
  const uint8_t *flow;
  uint32_t flow_bytes;
  const splash_resonators_t *resonators;
} splash_sound_t;

/* AICAflow's own splash's fanfare (splash_aicaflow_sound.c). */
extern const splash_sound_t splash_aicaflow_sound;

/* Installs the DSP program and uploads the bank and flow; AICAflow must be
 * running. Returns AFX_OK or the first error. */
int splash_audio_load(const splash_sound_t *sound);
int splash_audio_start(void);
/* True once the flow has played to its end, or never started. */
bool splash_audio_ended(void);
/* The instance's gain, 0-255, for a fade. */
void splash_audio_gain(uint8_t gain);
/* Stops the sound, frees the bank and flow and turns the DSP off. */
void splash_audio_unload(void);

#endif
