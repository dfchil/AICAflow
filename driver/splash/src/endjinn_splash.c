/* The sound for enDjinn's splash, the lamp engine: tools/endjinn_sound.c's
 * bank and flow, through the splashes' room and resonators on D. */
#include <aicaflow/endjinn_splash.h>
#include <aicaflow/result.h>

#include "endjinn_splash_assets.h"
#include "splash_audio.h"

/* A big hall, its combs on D3, A3 and D4, so that the deep D the smoke
 * swells on, the landing's gong and the glints ring on in it. */
static const splash_resonators_t hall = {
    .room_feedback = 26200, /* afx_dsp_program_room takes at most 26208 */
    .room_damping = 5000,
    .room_wet = 1.5,
    .hz = {146.83, 220.0, 293.66},
    .left = {0.5, 0.6, 0.3},
    .right = {0.5, 0.3, 0.6},
    .damp = 0.8,
    .ring_seconds = 2.6,
    .input = 0.4,
    .to_room = 0.3,
};

static const splash_sound_t sound = {
    endjinn_splash_bank, sizeof(endjinn_splash_bank), endjinn_splash_flow, sizeof(endjinn_splash_flow), &hall,
};

int afx_endjinn_splash_load(void *user) {
  (void)user;
  const int result = splash_audio_load(&sound);
  if (result != AFX_OK) {
    splash_audio_unload();
  }
  return result;
}

int afx_endjinn_splash_start(void *user) {
  (void)user;
  return splash_audio_start();
}

bool afx_endjinn_splash_ended(void *user) {
  (void)user;
  return splash_audio_ended();
}

void afx_endjinn_splash_gain(void *user, uint8_t gain) {
  (void)user;
  splash_audio_gain(gain);
}

void afx_endjinn_splash_unload(void *user) {
  (void)user;
  splash_audio_unload();
}
