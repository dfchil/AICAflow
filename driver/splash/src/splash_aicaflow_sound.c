#include "splash_assets.h"
#include "splash_audio.h"

/* The resonators, tuned to the chord the fanfare lands on: F2, C3 and A3.
 * The flow sends them the pulse and, softly, the landing chord, whose notes
 * are their tunings. Left and right weights: F2 in the middle, C3 left, A3
 * right. A short pulse puts the same energy into each harmonic, so the
 * higher combs, with fewer and stronger harmonics below the damping, are
 * turned down to match. */
static const afx_splash_resonators_t resonators = {
    .room_feedback = 25600,
    .room_damping = 12000,
    .room_wet = 1.25,
    .hz = {87.307, 130.813, 220.0},
    .left = {0.80, 0.85, 0.15},
    .right = {0.80, 0.35, 0.40},
    .damp = 0.35,
    .ring_seconds = 2.5,
    .input = 1.0,
    .to_room = 0.3,
};

const afx_splash_sound_t splash_aicaflow_sound = {
    splash_bank, sizeof(splash_bank), splash_flow, sizeof(splash_flow), &resonators,
};
