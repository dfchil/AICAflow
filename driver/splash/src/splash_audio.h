/* The splash's sound: the generated flow and bank and the DSP program they
 * play through. Internal to the library. */
#ifndef SPLASH_AUDIO_H
#define SPLASH_AUDIO_H

#include <stdbool.h>
#include <stdint.h>

/* Installs the DSP program and uploads the bank and flow; AICAflow must be
 * running. Returns AFX_OK or the first error. */
int splash_audio_load(void);
int splash_audio_start(void);
/* True once the flow has played to its end, or never started. */
bool splash_audio_ended(void);
/* The instance's gain, 0-255, for a fade. */
void splash_audio_gain(uint8_t gain);
/* Stops the sound, frees the bank and flow and turns the DSP off. */
void splash_audio_unload(void);

#endif
