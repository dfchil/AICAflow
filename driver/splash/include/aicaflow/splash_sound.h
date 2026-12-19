/* The splash library's sound player: a generated bank and flow, played once
 * through a DSP program of a small room and three resonators. AICAflow's
 * own splash plays its fanfare with it; a program's own splash, such as
 * enDjinn's, can play its sound the same way.
 *
 * Link driver/splash/libaicaflow_splash.a before
 * driver/sh4/libaicaflow_host.a and add driver/splash/include to the
 * include path. AICAflow must be initialised.
 *
 *   static const afx_splash_resonators_t room = {...};
 *   static const afx_splash_sound_t sound = {bank, sizeof(bank), flow, sizeof(flow), &room};
 *
 *   if (afx_splash_sound_load(&sound) != AFX_OK) afx_splash_sound_unload();
 *   afx_splash_sound_start();
 *   while (!afx_splash_sound_ended()) ...
 *   afx_splash_sound_unload();
 *
 * The bank and flow must be 32-byte aligned (tools/embed_assets.py writes
 * them so). Loading installs the DSP program; unloading turns the DSP off
 * and frees its ring, and frees the bank and flow, or after a stop frees
 * them as AICAflow recycles the stopped flow's instance. Install the
 * program's own DSP scene afterwards. One sound plays at a time, and not
 * while AICAflow's splash does. */
#ifndef AICAFLOW_SPLASH_SOUND_H
#define AICAFLOW_SPLASH_SOUND_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AFX_SPLASH_RESONATORS 3

/* The DSP program: a small room, and three damped feedback combs that ring
 * at chosen pitches. */
typedef struct {
  /* afx_dsp_program_room's feedback (at most 26208) and damping, and how
   * loud the room's own combs come out. */
  uint16_t room_feedback, room_damping;
  double room_wet;
  /* Each comb's pitch, and how much of it goes left and right. */
  double hz[AFX_SPLASH_RESONATORS], left[AFX_SPLASH_RESONATORS], right[AFX_SPLASH_RESONATORS];
  /* The one-pole low-pass in each comb's loop: 1 lets everything through,
   * less darkens each pass. */
  double damp;
  /* How long a comb rings, to -60 dB, at low frequencies. */
  double ring_seconds;
  /* The combs' input gain, and how much of them feeds the room. */
  double input, to_room;
} afx_splash_resonators_t;

typedef struct {
  const uint8_t *bank;
  uint32_t bank_bytes;
  const uint8_t *flow;
  uint32_t flow_bytes;
  const afx_splash_resonators_t *resonators;
} afx_splash_sound_t;

/* Installs the DSP program and uploads the bank and flow. Returns AFX_OK or
 * the first negative afx_result_t; after an error, unload frees what did
 * load. */
int afx_splash_sound_load(const afx_splash_sound_t *sound);
/* Starts the flow. Returns AFX_OK or the error. */
int afx_splash_sound_start(void);
/* True once the flow has played to its end, or never started. */
bool afx_splash_sound_ended(void);
/* The sound's gain, 255 full to 0 silent, for a fade. */
void afx_splash_sound_gain(uint8_t gain);
/* Stops the sound, frees the bank and flow and turns the DSP off. */
void afx_splash_sound_unload(void);

#ifdef __cplusplus
}
#endif

#endif
