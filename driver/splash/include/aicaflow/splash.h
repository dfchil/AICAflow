/* The AICAflow splash screen: the logo turning in out of the fog as
 * anti-aliased vector strips, while a short fanfare spells the name, A-C-A,
 * and lands on a chord that rings through the AICA's DSP. About 5.5 s with
 * the sound's tail.
 *
 * Link driver/splash/libaicaflow_splash.a before driver/sh4/libaicaflow_host.a
 * and add driver/splash/include to the include path. It needs only KOS and
 * AICAflow.
 *
 * Before the splash:
 * - the PVR is initialised (pvr_init) with the opaque and translucent lists;
 * - for the sound, AICAflow is initialised (afx_init). The splash installs
 *   its own DSP program and loads a small bank and flow. By the time it
 *   returns or afx_splash_end() does, the DSP is off and its ring free, and
 *   the bank and flow are freed, or after a skip are freed as AICAflow
 *   recycles the stopped flow's instance. Install the program's own DSP scene
 *   only after that.
 *
 * Loading behind the splash: another thread may read files and load
 * textures while the splash plays, but must leave AICAflow alone until the
 * splash is over: no banks, flows, scenes or DSP programs. Set .ready so the
 * logo stays up until the loading is done:
 *
 *   static atomic_bool loaded;
 *   static bool is_loaded(void *user) { (void)user; return loaded; }
 *   static void *load(void *arg) { ...; loaded = true; return NULL; }
 *
 *   kthread_t *loader = thd_create(0, load, NULL);
 *   afx_splash_options_t options = AFX_SPLASH_DEFAULTS;
 *   options.ready = is_loaded;
 *   afx_splash_run(&options);
 *   thd_join(loader, NULL);
 *   ... then upload the AICAflow assets the thread read into memory
 *
 * Texture uploads through the store queues wait for the end of each splash
 * frame.
 *
 * The PVR: called before the program has started it, afx_splash_run starts
 * it itself in the program's video mode and shuts it down again before it
 * returns; the program then starts it as usual, and a loader thread
 * meanwhile reads files but loads no textures. Called with the PVR running,
 * it draws into it, as the per-frame calls always do. The splash never
 * changes the colour depth.
 *
 * Colours: the default navy, black and the logo's solid colours are ones
 * RGB565 holds exactly, so in 16-bit modes they stay flat with the PVR's
 * dither on; only the fades, the fog and the one-pixel edges dither. A
 * background with red or blue off a multiple of 8, or green off a multiple
 * of 4, dithers in 16-bit.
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
 * Clear the screen to afx_splash_background(), the options' .background.
 * Start the options from AFX_SPLASH_DEFAULTS, whose background is the logo's
 * navy; any dark colour suits the logo. The splash centres itself on
 * vid_mode's resolution, with or without FSAA, and draws at z from about 0.4
 * to 1.1. */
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
    /* NULL, or asked every frame once the logo has landed and is about to
     * fade out: the logo stays up until it returns true. It runs on the
     * splash's thread. A skip fades out as soon as it is true. */
    bool (*ready)(void *user);
    void *user; /* passed to ready */
    /* The background, 0xRRGGBB: the screen, the fog and what the logo fades
     * from. The logo is light, made for a dark background. Pick one RGB565
     * holds exactly (see Colours above), such as black, to keep it flat in
     * 16-bit modes. */
    uint32_t background;
} afx_splash_options_t;

/* A deep navy close to the logo's dark-mode background (0x141a2e), moved to
 * the nearest colour RGB565 holds exactly. */
#define AFX_SPLASH_NAVY 0x181c30u

#define AFX_SPLASH_DEFAULTS                                                                    \
    {.sound = true, .skippable = true, .ready = NULL, .user = NULL, .background = AFX_SPLASH_NAVY}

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
/* Fades the splash out now, over half a second, or once ready says so. */
void afx_splash_skip(void);
/* Stops the sound and frees what afx_splash_begin set up. */
void afx_splash_end(void);
/* The background colour, 0xRRGGBB: the options' background, from
 * afx_splash_begin on. */
uint32_t afx_splash_background(void);

#ifdef __cplusplus
}
#endif

#endif
