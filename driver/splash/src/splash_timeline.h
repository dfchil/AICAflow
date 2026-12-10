/* The splash's timeline: where the camera is, how faded and how far into the
 * fog the logo is, and how much of the name is drawn, at each moment. The
 * sound (tools/splash_sound.c) is timed to it: its pulse train ends as the
 * camera reaches the chip, the A-C-A motif plays while it is close, and the
 * chord lands at 2.0 s with the logo, "flow" fading in with it. */
#ifndef SPLASH_TIMELINE_H
#define SPLASH_TIMELINE_H

#include <math.h>
#include <stddef.h>

#include "logo_strips.h"
#include "aicaflow_logo.h"

/* At zoom 1 the logo is this much of the screen's width. */
#define SPLASH_WIDTH_FRACTION (600.0f / 640.0f)
/* The zoom at which the mark, the chip, is `fill` of the screen's height. */
#define SPLASH_MARK_ZOOM(fill) ((fill) * 0.75f * AICAFLOW_VIEW_W / (SPLASH_WIDTH_FRACTION * AICAFLOW_MARK_H))
/* The closest zooms, of the whole logo and of the mark alone. The Makefile's
 * LOGO_MAX_PX_PER_UNIT and LOGO_MARK_MAX_PX_PER_UNIT must cover them. */
#define SPLASH_MAX_ZOOM 1.06f
#define SPLASH_MARK_MAX_ZOOM SPLASH_MARK_ZOOM(0.92f)
#define LOGO_CX (AICAFLOW_VIEW_X + AICAFLOW_VIEW_W * 0.5f)
#define LOGO_CY (AICAFLOW_VIEW_Y + AICAFLOW_VIEW_H * 0.5f)
#define MARK_CX (AICAFLOW_MARK_X + AICAFLOW_MARK_W * 0.5f)
#define MARK_CY (AICAFLOW_MARK_Y + AICAFLOW_MARK_H * 0.5f)
#define SPLASH_PI 3.14159265358979f

typedef struct {
  float zoom;  /* 1 = the logo SPLASH_WIDTH_FRACTION of the screen wide */
  float angle; /* radians, clockwise on screen */
  float fx, fy; /* logo point at the centre of the screen */
} splash_view_t;

typedef struct {
  float t0, t1;
  splash_view_t from, to;
} splash_move_t;

/* The chip alone turns into place from a quarter turn counter-clockwise and
 * far away, and comes close until it nearly fills the screen. "AICA"
 * appears while the camera is that close, out of sight to the right, and is
 * there when the camera pulls back to the whole logo, landing with the
 * fanfare's chord; "flow" fades in beside it as the chord rings. The logo
 * holds still while the chord rings, and drifts closer as it fades out
 * (splash_fade_zoom). Times in seconds. */
#define AT(zoom, degrees) {(zoom), (degrees) * (SPLASH_PI / 180.0f), LOGO_CX, LOGO_CY}
#define AT_MARK(fill, degrees) {SPLASH_MARK_ZOOM(fill), (degrees) * (SPLASH_PI / 180.0f), MARK_CX, MARK_CY}
static const splash_move_t splash_moves[] = {
    {0.0f, 1.2f, AT_MARK(0.13f, -90.0f), AT_MARK(0.88f, 0.0f)},
    {1.2f, 1.5f, AT_MARK(0.88f, 0.0f), AT_MARK(0.92f, 0.0f)},
    {1.5f, 2.0f, AT_MARK(0.92f, 0.0f), AT(1.0f, 0.0f)},
};
#undef AT
#undef AT_MARK
/* From here on the name is drawn too. The camera is close on the chip, so
 * the name is past the screen's right edge. */
#define NAME_FROM 1.35f
/* "flow" fades in over these seconds, from the chord's landing: short, so
 * the chord's attack lights it. */
#define WORD_FADE_FROM 2.0f
#define WORD_FADE_TO 2.25f
/* A short fade from the background so the first frame does not pop; the
 * fog does the rest of the fade-in. */
#define FADE_IN_END 0.3f
#define FADE_OUT_START 3.6f
#define FADE_OUT_END 4.2f
#define SPLASH_SECONDS 4.3f

/* Table fog stands for distance: a vertex's z (1/w) is the zoom, so the small,
 * far-away logo at the start sits deep in fog the colour of the background,
 * and it is clear once the zoom passes 1 / FOG_START_W. */
#define FOG_START_W 1.15f
#define FOG_END_W 2.8f

static inline float splash_clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* How far into the fog a zoom is: 0 clear, 1 all background. */
static inline float splash_fog(float zoom) {
  return splash_clamp((1.0f / zoom - FOG_START_W) / (FOG_END_W - FOG_START_W), 0.0f, 1.0f);
}

/* 0 = all background, 1 = full colour. The fade-out moves forward when the
 * splash is skipped. */
static inline float splash_fade(float t, float fade_out_start, float fade_out_end) {
  if (t < FADE_IN_END) {
    return t / FADE_IN_END;
  }
  if (t > fade_out_start) {
    return splash_clamp(1.0f - (t - fade_out_start) / (fade_out_end - fade_out_start), 0.0f, 1.0f);
  }
  return 1.0f;
}

/* How much closer the logo is, `out` of the way through its fade-out (0 to
 * 1): up to SPLASH_MAX_ZOOM, starting gently and speeding up as it fades, so
 * it moves on as it goes. */
static inline float splash_fade_zoom(float out) { return powf(SPLASH_MAX_ZOOM, out * out); }

/* How far "flow" has faded in: 0 not at all, 1 fully. Fast at first, then
 * settling, as the chord strikes and rings. */
static inline float splash_word_fade(float t) {
  const float u = splash_clamp((t - WORD_FADE_FROM) / (WORD_FADE_TO - WORD_FADE_FROM), 0.0f, 1.0f);
  return 1.0f - (1.0f - u) * (1.0f - u);
}

/* Ease in and out. */
static inline float splash_ease(float u) {
  return u < 0.5f ? 4.0f * u * u * u : 1.0f - 4.0f * (1.0f - u) * (1.0f - u) * (1.0f - u);
}

static inline splash_view_t splash_view_at(float t) {
  splash_view_t v = splash_moves[0].from;
  for (size_t i = 0; i < sizeof(splash_moves) / sizeof(splash_moves[0]); i++) {
    const splash_move_t *m = &splash_moves[i];
    if (t < m->t0) {
      break;
    }
    if (t >= m->t1) {
      v = m->to;
      continue;
    }
    const float e = splash_ease((t - m->t0) / (m->t1 - m->t0));
    /* Zoom moves evenly on a log scale and the angle linearly. The focus
     * moves so that one logo point stays still on the screen, as a camera
     * pulling straight back would see it, when the angle does not change. */
    v.zoom = m->from.zoom * powf(m->to.zoom / m->from.zoom, e);
    v.angle = m->from.angle + (m->to.angle - m->from.angle) * e;
    if (fabsf(m->to.zoom - m->from.zoom) > 1e-6f) {
      const float k = m->from.zoom / (m->to.zoom - m->from.zoom);
      const float px = m->to.fx + (m->to.fx - m->from.fx) * k, py = m->to.fy + (m->to.fy - m->from.fy) * k;
      v.fx = px + (m->from.fx - px) * (m->from.zoom / v.zoom);
      v.fy = py + (m->from.fy - py) * (m->from.zoom / v.zoom);
    } else {
      v.fx = m->from.fx + (m->to.fx - m->from.fx) * e;
      v.fy = m->from.fy + (m->to.fy - m->from.fy) * e;
    }
    break;
  }
  return v;
}

#endif
