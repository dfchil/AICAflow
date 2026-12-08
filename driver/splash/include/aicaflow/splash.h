/* The AICAflow splash screen: the logo turning in out of the fog as
 * anti-aliased vector strips, while a pulse struck in an accelerating train
 * rings the AICA's DSP into a chord. About 7.7 s with the sound's tail.
 *
 * Link driver/splash/libaicaflow_splash.a before driver/sh4/libaicaflow_host.a
 * and add driver/splash/include to the include path. It needs only KOS and
 * AICAflow.
 *
 * Before the splash:
 * - the PVR is initialised (pvr_init) with the opaque and translucent lists;
 * - for the sound, AICAflow is initialised (afx_init). Run the splash before
 *   installing a DSP scene or loading the program's own assets: it installs
 *   its own DSP program and loads a small bank and flow, and frees all of it
 *   again, the DSP turned off, by the time it returns or afx_splash_end().
 *
 * The splash sets the PVR's fog table and fog colour; a program that uses
 * table fog sets its own again afterwards.
 *
 * Simplest use, which owns the screen until the splash is over:
 *
 *   afx_splash_options_t options = AFX_SPLASH_DEFAULTS;
 *   afx_splash_run(&options);
 *
 * Or, from a program's own frame loop, per frame:
 *
 *   afx_splash_begin(&options);                   once
 *   running = afx_splash_update(seconds);         seconds since the last frame
 *   afx_splash_draw_opaque();                     inside the open OP list
 *   afx_splash_draw_translucent();                inside the open TR list
 *   afx_splash_end();                             once update returns false
 *
 * Clear the screen to afx_splash_background(). The splash centres itself on
 * vid_mode's resolution and draws at z from about 0.4 to 1.1. */
#ifndef AICAFLOW_SPLASH_H
#define AICAFLOW_SPLASH_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool sound;     /* Play the sound. AICAflow must be initialised. */
    bool skippable; /* afx_splash_run only: START or A on any controller skips. */
} afx_splash_options_t;

#define AFX_SPLASH_DEFAULTS {.sound = true, .skippable = true}

/* Runs the whole splash: a PVR scene per frame until it is over, then
 * afx_splash_end(). Returns AFX_OK, or the negative afx_result_t that kept
 * the sound from playing; the picture plays either way. */
int afx_splash_run(const afx_splash_options_t *options);

/* Sets the splash up: the fog table, the polygon headers and, with sound, its
 * DSP program, bank and flow. Returns as afx_splash_run does. The sound
 * starts with the first afx_splash_update. */
int afx_splash_begin(const afx_splash_options_t *options);
/* Moves the splash on by seconds. Returns false once it is over: the picture
 * faded out and the sound rung out. */
bool afx_splash_update(float seconds);
/* Draw the current frame into the open opaque or translucent list, with
 * direct rendering. XMTRX is left as it was. */
void afx_splash_draw_opaque(void);
void afx_splash_draw_translucent(void);
/* Fades the splash out now, over half a second. */
void afx_splash_skip(void);
/* Stops the sound and frees what afx_splash_begin set up. */
void afx_splash_end(void);
/* The background colour, 0xRRGGBB. */
uint32_t afx_splash_background(void);

#ifdef __cplusplus
}
#endif

#endif
