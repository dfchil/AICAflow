#include <aicaflow/splash_sound.h>

#include "splash_dsp.h"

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

/* AICAflow is already running: the program started it. The scene goes in
 * first, so its delay ring does not split the asset arena. */
int afx_splash_sound_load(const afx_splash_sound_t *sound) {
  afx_dsp_program_t program;
  bank = (afx_bank_t){0};
  flow = 0;
  instance = 0;
  seen_running = false;
  int result = splash_resonator_room(&program, sound->resonators);
  if (!result) {
    result = afx_dsp_scene_program(&program, sizeof(program));
  }
  scene_installed = result == AFX_OK;
  if (!result) {
    result = afx_bank_load_memory(&bank, sound->bank, sound->bank_bytes);
  }
  if (!result) {
    result = afx_bank_flow_upload(&bank, sound->flow, sound->flow_bytes, &flow);
  }
  return result;
}

int afx_splash_sound_start(void) { return afx_instance_activate(flow, &instance); }

/* Polled rather than through the end callback, which belongs to the program. */
bool afx_splash_sound_ended(void) {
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

void afx_splash_sound_gain(uint8_t gain) {
  if (instance) {
    (void)afx_instance_gain(instance, gain);
  }
}

/* A flow or bank still in use is freed once its instance is recycled. */
void afx_splash_sound_unload(void) {
  if (instance && !afx_splash_sound_ended()) {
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
