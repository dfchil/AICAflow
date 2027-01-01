/* The AICAflow splash: the logo SVG drawn as anti-aliased triangle strips.
 * The chip turns in out of the fog and comes close; the camera pulls back to
 * the logo, "AICA" now beside the chip, and "flow" fades in as the chord
 * lands. The logo holds, then drifts closer as it fades out. The timeline is
 * in splash_timeline.h. AICAflow plays the sound (splash_audio.c): a fanfare
 * made by tools/splash_sound.c starts with the first update and runs on the
 * ARM7 by itself, through a DSP program, its chord landing as the logo does.
 *
 * tools/svg2strips.py turns the SVG into centre-line frames. Each frame, every
 * stroke becomes an opaque core strip (OP list) and a one-pixel alpha feather
 * on each side (TR list). The offsets along the normals are worked out per
 * frame from the current zoom, so the feather stays one screen pixel wide
 * however close the camera is. No textures: the pulse's gradient is in the
 * vertex colours.
 *
 * The view is a 2D affine transform loaded into XMTRX with KOS's mat_load and
 * applied with one FTRV a vertex (mat_trans_single3_nodiv). */
#include <aicaflow/splash.h>
#include <aicaflow/host.h>

#include <arch/timer.h>
#include <dc/fmath.h>
#include <dc/maple.h>
#include <dc/maple/controller.h>
#include <dc/matrix.h>
#include <dc/pvr.h>
#include <dc/video.h>

#include <math.h>
#include <stdalign.h>
#include <stddef.h>

#include "splash_audio.h"
#include "splash_timeline.h"

#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

/* After the picture, the sound rings out for SOUND_TAIL once its flow has
 * ended, but for no longer than SOUND_TAIL_MAX past the picture. */
#define SOUND_TAIL 1.2f
#define SOUND_TAIL_MAX 2.0f
/* A skip fades out over this long. */
#define SKIP_SECONDS 0.5f
/* The sound's fade is counted in the sound chip's ticks of 44 samples, a
 * little under a millisecond each. */
#define FADE_TICKS_PER_SECOND 1000.0f
/* The sound is down this far into the skip's fade; the rest is for the
 * DSP's rings to die in, so the sound is over when the picture is and the
 * DSP is turned off. */
#define SKIP_SOUND_PART 0.7f
/* The rings are damped to die (60 dB) in this part of the skip's fade. On
 * the console a shorter time is heard as a step down where the skip begins;
 * with this one the level at the end is 1-2 % of the whole splash's. */
#define SKIP_RING_PART 0.6f

typedef struct {
  bool active;
  bool sound;   /* the sound is loaded and playing */
  bool started; /* the first update has been */
  bool skip_asked, skipped;
  bool sound_fading; /* the skip's fade of the sound has been sent */
  bool (*ready)(void *user);
  void *user;
  bool released; /* ready has said yes, or there is no ready */
  float t;     /* the timeline: seconds since the first update, less any hold */
  float clock; /* seconds since the first update */
  float fade_out_start, fade_out_end;
  float picture_end;  /* on the timeline, when the picture is over */
  float picture_over; /* on the clock, when it was over, or < 0 */
  float flow_ended;   /* on the clock, when the flow was first seen ended, or < 0 */
  splash_view_t view;
  size_t strokes; /* how many strokes to draw: the mark's, or all */
  int32_t fade_q; /* 0 = all background colour, 256 = full colour */
  int32_t word_q; /* the same for "flow", which fades in later */
  uint32_t bg;    /* the background, 0xRRGGBB */
  float cx, cy;   /* the screen's centre in pixels */
  float width_px; /* the logo's width at zoom 1 */
  float xscale;   /* 2 with FSAA, which renders twice as wide, else 1 */
  pvr_poly_hdr_t core_hdr, feather_hdr;
} splash_state_t;

static splash_state_t s;

/* Paint order only scales z by a hair, which leaves the fog the same on
 * every layer. */
static inline float depth_z(uint16_t depth) { return s.view.zoom * (1.0f + 0.001f * (float)depth); }

/* A frame's colour carries the stroke's opacity as alpha. It is blended over
 * the background here, and the fade, fade_q, is a further blend towards the
 * background: both in one weight, 0 to 256. The result is opaque RGB. */
static inline uint32_t faded(uint32_t argb, int32_t fade_q) {
  const uint32_t a = argb >> 24;
  const int32_t q = (int32_t)(((a + (a >> 7)) * (uint32_t)fade_q) >> 8);
  uint32_t out = 0;
  for (int shift = 0; shift <= 16; shift += 8) {
    const int32_t bg = (int32_t)((s.bg >> shift) & 0xffu);
    const int32_t c = (int32_t)((argb >> shift) & 0xffu);
    out |= (uint32_t)(bg + (((c - bg) * q) >> 8)) << shift;
  }
  return out;
}

static inline float channel(uint32_t rgb, int shift) { return (float)((rgb >> shift) & 0xffu) / 255.0f; }

static inline float px_per_unit(void) { return s.view.zoom * (s.width_px / AICAFLOW_VIEW_W); }

/* XMTRX = FSAA stretch * screen centre * rotation * zoom * (-focus): logo
 * units to render pixels, x' = a x + b y + tx and y' = c x + d y + ty. With
 * FSAA the PVR renders twice as wide and scales x down, so x is doubled after
 * the rest; the offsets, worked out in screen pixels, come out right with it.
 * XMTRX holds a matrix by columns. What XMTRX held goes to saved. */
static void load_view(matrix_t *saved) {
  alignas(32) matrix_t m = {{0}};
  float sn, cs;
  const float k = px_per_unit();
  fsincosr(s.view.angle, &sn, &cs);
  const float a = k * cs, b = -k * sn, c = k * sn, d = k * cs;
  m[0][0] = a * s.xscale;
  m[0][1] = c;
  m[1][0] = b * s.xscale;
  m[1][1] = d;
  m[2][2] = 1.0f;
  m[3][0] = (s.cx - a * s.view.fx - b * s.view.fy) * s.xscale;
  m[3][1] = s.cy - c * s.view.fx - d * s.view.fy;
  m[3][3] = 1.0f;
  mat_store(saved);
  mat_load(&m);
}

static inline void put_vertex(const logo_frame_t *f, float offset, float z, uint32_t argb, int last) {
  float x = f->x + f->nx * offset, y = f->y + f->ny * offset, w = 0.0f;
  mat_trans_single3_nodiv(x, y, w);
  pvr_vertex_t *v = (pvr_vertex_t *)pvr_dr_target();
  v->flags = last ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX;
  v->x = x;
  v->y = y;
  v->z = z;
  v->u = 0.0f;
  v->v = 0.0f;
  v->argb = argb;
  v->oargb = 0;
  pvr_dr_commit(v);
}

static void put_header(const pvr_poly_hdr_t *src) {
  pvr_poly_hdr_t *hdr = (pvr_poly_hdr_t *)pvr_dr_target();
  *hdr = *src;
  pvr_dr_commit(hdr);
}

static bool visible(void) { return s.active && s.fade_q > 0; }

static inline int32_t stroke_fade(size_t n) { return n >= AICAFLOW_WORD_FIRST ? s.word_q : s.fade_q; }

/* Opaque cores: from one inner edge to the other. Thin strokes at small
 * zooms have no core, only the two feathers meeting in the middle. */
void afx_splash_draw_opaque(void) {
  if (!visible()) {
    return;
  }
  alignas(32) matrix_t saved;
  const float k = px_per_unit();
  load_view(&saved);
  put_header(&s.core_hdr);
  for (size_t n = 0; n < s.strokes; n++) {
    const logo_stroke_t *st = &aicaflow_strokes[n];
    const float inner_px = st->r * k - 0.5f;
    if (inner_px <= 0.0f) {
      continue;
    }
    const float inner = inner_px / k, z = depth_z(st->depth);
    const int32_t fade_q = stroke_fade(n);
    const logo_frame_t *f = &aicaflow_frames[st->first];
    for (uint16_t i = 0; i < st->count; i++) {
      const uint32_t argb = 0xff000000u | faded(f[i].rgb, fade_q);
      put_vertex(&f[i], inner, z, argb, 0);
      put_vertex(&f[i], -inner, z, argb, i + 1u == st->count);
    }
  }
  mat_load(&saved);
}

/* Feathers: one pixel from the inner edge (alpha = coverage) to the outer
 * edge (alpha 0), on each side. A side skips the frames that turn inside the
 * stroke; the last frame is always shared, so it ends each strip. */
void afx_splash_draw_translucent(void) {
  if (!visible()) {
    return;
  }
  alignas(32) matrix_t saved;
  const float k = px_per_unit();
  load_view(&saved);
  put_header(&s.feather_hdr);
  for (size_t n = 0; n < s.strokes; n++) {
    const logo_stroke_t *st = &aicaflow_strokes[n];
    const float r_px = st->r * k;
    const float inner = fmaxf(0.0f, r_px - 0.5f) / k, outer = (r_px + 0.5f) / k;
    const uint32_t alpha = (uint32_t)(fminf(1.0f, 2.0f * r_px) * 255.0f + 0.5f) << 24;
    const float z = depth_z(st->depth);
    const int32_t fade_q = stroke_fade(n);
    const logo_frame_t *f = &aicaflow_frames[st->first];
    for (int side = 1; side >= -1; side -= 2) {
      for (uint16_t i = 0; i < st->count; i++) {
        if (f[i].side == -side) {
          continue;
        }
        const int last = i + 1u == st->count;
        const uint32_t rgb = faded(f[i].rgb, fade_q);
        put_vertex(&f[i], (float)side * outer, z, rgb, 0);
        put_vertex(&f[i], (float)side * inner, z, alpha | rgb, last);
      }
    }
  }
  mat_load(&saved);
}

/* The PVR looks fog up by 16 * log2(density * z), z being the 1/w a vertex
 * carries, clamped to at least entry 0: 16 entries an octave, linear within
 * each. With FOG_DENSITY 4 the splash's z of 0.5 to 3.7 lands on entries 16
 * to 62. Entry k stands for z = 2^(k >> 4) * (1 + (k & 15) / 16) / density;
 * the table holds linear fog over w = 1/z, from FOG_START_W (none) to
 * FOG_END_W (all background). */
#define FOG_DENSITY 4.0f
static void fog_setup(void) {
  float table[129];
  for (int k = 0; k <= 128; k++) {
    const float z = ldexpf(1.0f + (float)(k & 15) / 16.0f, k >> 4) / FOG_DENSITY;
    table[k] = splash_clamp((1.0f / z - FOG_START_W) / (FOG_END_W - FOG_START_W), 0.0f, 1.0f);
  }
  pvr_fog_table_color(1.0f, channel(s.bg, 16), channel(s.bg, 8), channel(s.bg, 0));
  pvr_fog_far_depth(FOG_DENSITY);
  pvr_fog_table_custom(table);
}

static void compile_header(pvr_poly_hdr_t *hdr, pvr_list_t list) {
  pvr_poly_cxt_t cxt;
  pvr_poly_cxt_col(&cxt, list); /* Gouraud-shaded vertex colours */
  cxt.gen.culling = PVR_CULLING_NONE;
  cxt.gen.fog_type = PVR_FOG_TABLE;
  pvr_poly_compile(hdr, &cxt);
}

uint32_t afx_splash_background(void) { return s.bg; }

/* The PVR's own FSAA bit, the one that makes it scale x down: read from the
 * hardware, so the splash draws as the PVR scales whatever set it. */
static float fsaa_xscale(void) { return PVR_GET(PVR_SCALER_CFG) & PVR_SCALER_CFG_FSAA ? 2.0f : 1.0f; }

int afx_splash_begin(const afx_splash_options_t *options) {
  const afx_splash_options_t defaults = AFX_SPLASH_DEFAULTS;
  if (!options) {
    options = &defaults;
  }
  afx_splash_end();
  s = (splash_state_t){0};
  s.fade_out_start = FADE_OUT_START;
  s.fade_out_end = FADE_OUT_END;
  s.picture_end = SPLASH_SECONDS;
  s.picture_over = -1.0f;
  s.flow_ended = -1.0f;
  s.ready = options->ready;
  s.user = options->user;
  s.released = !options->ready;
  s.view = splash_view_at(0.0f);
  s.strokes = AICAFLOW_MARK_STROKES;
  s.cx = (float)vid_mode->width * 0.5f;
  s.cy = (float)vid_mode->height * 0.5f;
  s.width_px = (float)vid_mode->width * SPLASH_WIDTH_FRACTION;
  s.xscale = fsaa_xscale();
  s.bg = options->background & 0xffffffu;
  fog_setup();
  compile_header(&s.core_hdr, PVR_LIST_OP_POLY);
  compile_header(&s.feather_hdr, PVR_LIST_TR_POLY);
  s.active = true;
  int result = AFX_OK;
  if (options->sound) {
    result = splash_audio_load();
    if (result != AFX_OK) {
      splash_audio_unload();
    }
    s.sound = result == AFX_OK;
  }
  return result;
}

/* Fades out from wherever the fade is now, down to nothing in SKIP_SECONDS
 * or less. */
static void fade_out_now(void) {
  s.skipped = true;
  if (s.t >= s.picture_end) {
    return; /* only the sound's tail was left */
  }
  const float now = splash_fade(s.t, s.fade_out_start, s.fade_out_end);
  s.fade_out_start = s.t - (1.0f - now) * SKIP_SECONDS;
  s.fade_out_end = s.fade_out_start + SKIP_SECONDS;
  s.picture_end = fminf(s.picture_end, s.fade_out_end);
}

bool afx_splash_update(float seconds) {
  if (!s.active) {
    return false;
  }
  /* The first update starts the clock and the sound together. */
  if (!s.started) {
    s.started = true;
    if (s.sound && splash_audio_start() != AFX_OK) {
      splash_audio_unload();
      s.sound = false;
    }
  } else {
    s.clock += seconds;
    s.t += seconds;
  }
  /* Hold the landed logo, just before its fade-out, until the program is
   * ready; a skip asks straight away. */
  if (!s.released && (s.t >= FADE_OUT_START || s.skip_asked)) {
    if (s.ready(s.user)) {
      s.released = true;
    } else if (s.t > FADE_OUT_START) {
      s.t = FADE_OUT_START;
    }
  }
  if (s.skip_asked && s.released && !s.skipped) {
    fade_out_now();
  }
  const float t = s.t;
  s.xscale = fsaa_xscale(); /* a program may switch FSAA between frames */
  const float fade = splash_fade(t, s.fade_out_start, s.fade_out_end);
  s.view = splash_view_at(fminf(t, SPLASH_SECONDS));
  if (t > s.fade_out_start) {
    s.view.zoom *= splash_fade_zoom(1.0f - fade); /* a skip's fade-out drifts too */
  }
  s.strokes = t >= NAME_FROM ? ARRAY_LEN(aicaflow_strokes) : AICAFLOW_MARK_STROKES;
  s.fade_q = t >= s.picture_end ? 0 : (int32_t)(fade * 256.0f + 0.5f);
  s.word_q = (int32_t)((float)s.fade_q * splash_word_fade(t) + 0.5f);
  if (s.sound) {
    if (s.skipped && !s.sound_fading) {
      /* Said once: the sound side turns the sound down by itself, and the
       * rings, damped, die in what is left of the picture's fade. */
      const float left = splash_clamp(s.fade_out_end - t, 0.0f, SKIP_SECONDS);
      s.sound_fading = splash_audio_fade((uint32_t)(left * SKIP_SOUND_PART * FADE_TICKS_PER_SECOND),
                                         left * SKIP_RING_PART) == AFX_OK;
    }
    if (s.flow_ended < 0.0f && splash_audio_ended()) {
      s.flow_ended = s.clock;
    }
  }
  if (t < s.picture_end) {
    return true;
  }
  if (s.picture_over < 0.0f) {
    s.picture_over = s.clock;
  }
  if (!s.sound || s.skipped) {
    return false;
  }
  /* The picture is over: let the DSP ring out after the flow's end. */
  if (s.flow_ended >= 0.0f) {
    return s.clock < s.flow_ended + SOUND_TAIL;
  }
  return s.clock < s.picture_over + SOUND_TAIL_MAX;
}

void afx_splash_skip(void) {
  if (s.active) {
    s.skip_asked = true;
  }
}

void afx_splash_end(void) {
  if (s.active && s.sound) {
    splash_audio_unload();
  }
  s.active = false;
  s.sound = false;
}

/* START or A on any controller, pressed since the last call. */
static bool skip_pressed(uint32_t *held) {
  uint32_t now = 0;
  MAPLE_FOREACH_BEGIN(MAPLE_FUNC_CONTROLLER, cont_state_t, st)
  now |= st->buttons & (CONT_START | CONT_A);
  MAPLE_FOREACH_END()
  const bool pressed = (now & ~*held) != 0;
  *held = now;
  return pressed;
}

/* The splash's own PVR, in the program's video mode, colour depth and all:
 * what it draws needs only the opaque and translucent lists, and its edges
 * carry their own anti-aliasing. */
static const pvr_init_params_t own_pvr_params = {
    .opb_sizes = {PVR_BINSIZE_16, PVR_BINSIZE_0, PVR_BINSIZE_16, PVR_BINSIZE_0, PVR_BINSIZE_0},
    .vertex_buf_size = 512 * 1024,
    .opb_overflow_count = 3,
};

/* Starts the PVR if the program has not. Returns whether it did. */
static bool own_pvr(uint32_t bg) {
  pvr_stats_t stats;
  if (pvr_get_stats(&stats) == 0) {
    return false;
  }
  vid_clear((bg >> 16) & 0xffu, (bg >> 8) & 0xffu, bg & 0xffu);
  pvr_init(&own_pvr_params);
  return true;
}

/* Shuts the splash's own PVR down again, the screen left on the background. */
static void give_back_pvr(bool own, uint32_t bg) {
  if (!own) {
    return;
  }
  pvr_shutdown();
  vid_clear((bg >> 16) & 0xffu, (bg >> 8) & 0xffu, bg & 0xffu);
}

int afx_splash_run(const afx_splash_options_t *options) {
  const afx_splash_options_t defaults = AFX_SPLASH_DEFAULTS;
  if (!options) {
    options = &defaults;
  }
  const uint32_t bg = options->background & 0xffffffu;
  const bool own = own_pvr(bg);
  const int result = afx_splash_begin(options);
  pvr_set_bg_color(channel(bg, 16), channel(bg, 8), channel(bg, 0));
  uint32_t held = 0;
  (void)skip_pressed(&held); /* a button already down does not skip */
  uint64_t last = timer_us_gettime64();
  bool running = afx_splash_update(0.0f);
  while (running) {
    pvr_wait_ready();
    pvr_scene_begin();
    pvr_list_begin(PVR_LIST_OP_POLY);
    afx_splash_draw_opaque();
    pvr_list_finish();
    pvr_list_begin(PVR_LIST_TR_POLY);
    afx_splash_draw_translucent();
    pvr_list_finish();
    pvr_scene_finish();
    if (options->skippable && skip_pressed(&held)) {
      afx_splash_skip();
    }
    const uint64_t now = timer_us_gettime64();
    running = afx_splash_update((float)(now - last) * 1e-6f);
    last = now;
  }
  afx_splash_end();
  give_back_pvr(own, bg);
  return result;
}
