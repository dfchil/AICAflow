/* The splash's timeline: where the camera is, how faded and how far into the
 * fog the logo is, at each moment. The picture and the sound both read it. */
#ifndef SPLASH_TIMELINE_H
#define SPLASH_TIMELINE_H

#include <math.h>
#include <stddef.h>

#include "logo_strips.h"
#include "aicaflow_logo.h"

/* At zoom 1 the logo is this much of the screen's width. */
#define SPLASH_WIDTH_FRACTION (600.0f / 640.0f)
/* The closest zoom; LOGO_MAX_PX_PER_UNIT in the Makefile must cover it. */
#define SPLASH_MAX_ZOOM 1.04f
#define LOGO_CX (AICAFLOW_VIEW_X + AICAFLOW_VIEW_W * 0.5f)
#define LOGO_CY (AICAFLOW_VIEW_Y + AICAFLOW_VIEW_H * 0.5f)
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

/* Turn into place from a quarter turn counter-clockwise and further away,
 * landing as the sound's last strike does, then drift slightly closer while
 * it rings. Times in seconds. */
#define AT(zoom, degrees) {(zoom), (degrees) * (SPLASH_PI / 180.0f), LOGO_CX, LOGO_CY}
static const splash_move_t splash_moves[] = {
    {0.0f, 3.6f, AT(0.45f, -90.0f), AT(1.0f, 0.0f)},
    {3.6f, 6.0f, AT(1.0f, 0.0f), AT(SPLASH_MAX_ZOOM, 0.0f)},
};
#undef AT
/* A short fade from the background so the first frame does not pop; the
 * fog does the rest of the fade-in. */
#define FADE_IN_END 0.4f
#define FADE_OUT_START 5.4f
#define FADE_OUT_END 6.0f
#define SPLASH_SECONDS 6.2f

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
    /* Zoom moves evenly on a log scale; the rest moves linearly. */
    v.zoom = m->from.zoom * powf(m->to.zoom / m->from.zoom, e);
    v.angle = m->from.angle + (m->to.angle - m->from.angle) * e;
    v.fx = m->from.fx + (m->to.fx - m->from.fx) * e;
    v.fy = m->from.fy + (m->to.fy - m->from.fy) * e;
    break;
  }
  return v;
}

/* Where the sound sits in the logo, in logo units. The chord's tones lie
 * along its middle line, bass at the centre and each higher tone further out,
 * alternating sides; the pulse is where the logo draws it, in the chip. */
#define SPLASH_PULSE_X 81.0f
#define SPLASH_PULSE_Y 100.0f
static inline void splash_lane_point(int lane, int tone_lanes, float *x, float *y) {
  if (lane >= tone_lanes) {
    *x = SPLASH_PULSE_X;
    *y = SPLASH_PULSE_Y;
    return;
  }
  const float reach = AICAFLOW_VIEW_W * 0.5f - 30.0f;
  const float side = lane & 1 ? 1.0f : -1.0f;
  *x = LOGO_CX + side * reach * (float)lane / (float)(tone_lanes - 1);
  *y = LOGO_CY;
}

#endif
