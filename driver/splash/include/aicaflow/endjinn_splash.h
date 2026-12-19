/* The sound for enDjinn's splash (enDjinn's <enDjinn/enj_splash.h>), played
 * by AICAflow: the lamp engine, timed to the picture. A brass lamp glints
 * and its lid clanks; its engine chugs and ticks at the picture's crank
 * speed over a flywheel's whir; the smoke swirls up over low air and a deep
 * D, is pulled into the logo and lands with a boom, a gong and glints; its
 * tail's pixels spark into place, the smoke lifts off over a bowed gong, a
 * glint sweeps up as the eyes open, and the blink ticks twice, all ringing
 * on in a hall tuned to D. About 5.8 s.
 *
 * Link driver/splash/libaicaflow_splash.a before
 * driver/sh4/libaicaflow_host.a and add driver/splash/include to the
 * include path. AICAflow must be initialised. The functions take the
 * enDjinn splash's sound calls' arguments, so an enDjinn program hands them
 * over as they are:
 *
 *   #include <aicaflow/endjinn_splash.h>
 *   #include <enDjinn/enj_splash.h>
 *
 *   static const enj_splash_sound_t sound = AFX_ENDJINN_SPLASH_SOUND;
 *   enj_splash_options_t options = ENJ_SPLASH_DEFAULTS;
 *   options.sound = &sound;
 *   enj_splash_push(&options);
 *
 * As AICAflow's own splash does, the sound installs its own DSP program and
 * loads a bank (75 KB) and a flow (18 KB); when it is unloaded the DSP is off and
 * its ring free, and the bank and flow are freed, or after a skip are freed
 * as AICAflow recycles the stopped flow's instance. Install the program's
 * own DSP scene afterwards. It cannot play while AICAflow's splash does. */
#ifndef AICAFLOW_ENDJINN_SPLASH_H
#define AICAFLOW_ENDJINN_SPLASH_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Installs the DSP program and uploads the bank and flow. Returns AFX_OK, or
 * the negative afx_result_t that kept it from loading, having freed what
 * did load. */
int afx_endjinn_splash_load(void *user);
/* Starts the flow. Returns AFX_OK or the error. */
int afx_endjinn_splash_start(void *user);
/* True once the flow has played to its end. */
bool afx_endjinn_splash_ended(void *user);
/* The sound's gain, 255 full to 0 silent. */
void afx_endjinn_splash_gain(void *user, uint8_t gain);
/* Stops the sound, frees the bank and flow and turns the DSP off. */
void afx_endjinn_splash_unload(void *user);

/* An initialiser for enDjinn's enj_splash_sound_t. */
#define AFX_ENDJINN_SPLASH_SOUND                                                                   \
  {afx_endjinn_splash_load, afx_endjinn_splash_start, afx_endjinn_splash_ended, afx_endjinn_splash_gain, \
   afx_endjinn_splash_unload, NULL}

#ifdef __cplusplus
}
#endif

#endif
