/* The splash's sound: an AICAflow flow from tools/splash_sound.c, the DSP
 * program it plays through, and, in the variants that follow the picture,
 * the lane modifiers the program steers each frame. No enDjinn or KOS here, so
 * an offline renderer on the host backend can drive it as the splash does.
 *
 * The variant is chosen at build time (SPLASH_SOUND in local.cfg.mk), which
 * defines SPLASH_SOUND_FOLLOW and SPLASH_SOUND_PULSE to 0 or 1. */
#ifndef SPLASH_AUDIO_H
#define SPLASH_AUDIO_H

#include <stdint.h>

#ifndef SPLASH_SOUND_FOLLOW
#define SPLASH_SOUND_FOLLOW 0
#endif
#ifndef SPLASH_SOUND_PULSE
#define SPLASH_SOUND_PULSE 0
#endif

/* Lanes 0-15 are the chord's tones from low to high, lane 16 the pulse. */
#define SPLASH_AUDIO_TONE_LANES 16
#define SPLASH_AUDIO_LANES 17

/* Starts AICAflow, installs the DSP program and uploads the bank and flow.
 * Returns AFX_OK or the first error; without sound the splash still runs. */
int splash_audio_load(const void *firmware, uint32_t firmware_bytes, const void *bank,
                      uint32_t bank_bytes, const void *flow, uint32_t flow_bytes);
int splash_audio_start(void);
/* Places each lane in the picture. screen_x is where the lane's point of the
 * logo is across the screen, -1 at the left edge to 1 at the right; distance
 * runs from 0, close, to 1, lost in the fog. Only sends what changed. Does
 * nothing unless the variant follows the picture. */
void splash_audio_follow(const float screen_x[SPLASH_AUDIO_LANES], float distance);
int splash_audio_ended(void);
/* Disables the DSP and frees everything; call once the tail has rung out. */
void splash_audio_unload(void);

#endif
