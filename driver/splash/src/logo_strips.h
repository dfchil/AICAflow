#ifndef LOGO_STRIPS_H
#define LOGO_STRIPS_H
#include <stdint.h>

/** A point on a stroke's centre line, in logo (SVG) units.
 * (nx, ny) is the unit normal times the mitre factor at a bend. side is 0 when
 * both edge feathers use the frame and +1 or -1 when only that side's feather
 * does (the other side lies inside the stroke). */
typedef struct {
  float x, y, nx, ny;
  uint32_t rgb;
  int32_t side;
} logo_frame_t;

/** One stroke: `count` frames from `first`, half-width `r` in logo units,
 * drawn at paint-order `depth`. */
typedef struct {
  uint16_t first;
  uint16_t count;
  uint16_t depth;
  float r;
} logo_stroke_t;

#endif
