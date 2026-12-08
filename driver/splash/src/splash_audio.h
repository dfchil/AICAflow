/* The splash's sound: the generated flow and bank, the DSP program they play
 * through, and, when the assets were generated to follow the picture, the
 * lane modifiers the splash steers each frame. Internal to the library. */
#ifndef SPLASH_AUDIO_H
#define SPLASH_AUDIO_H

#include <stdbool.h>
#include <stdint.h>

/* SPLASH_SOUND_FOLLOW and SPLASH_SOUND_PULSE, as the assets were made. */
#include "splash_assets.h"

/* Lanes 0-15 are the chord's tones from low to high, lane 16 the pulse. */
#define SPLASH_AUDIO_TONE_LANES 16
#define SPLASH_AUDIO_LANES 17

/* Installs the DSP program and uploads the bank and flow; AICAflow must be
 * running. Returns AFX_OK or the first error. */
int splash_audio_load(void);
int splash_audio_start(void);
/* True once the flow has played to its end, or never started. */
bool splash_audio_ended(void);
/* The instance's gain, 0-255, for a fade. */
void splash_audio_gain(uint8_t gain);
/* Places each lane in the picture. screen_x is where the lane's point of the
 * logo is across the screen, -1 at the left edge to 1 at the right; distance
 * runs from 0, close, to 1, lost in the fog. Only sends what changed. Does
 * nothing unless the assets follow the picture. */
void splash_audio_follow(const float screen_x[SPLASH_AUDIO_LANES], float distance);
/* Stops the sound, frees the bank and flow and turns the DSP off. */
void splash_audio_unload(void);

#endif
