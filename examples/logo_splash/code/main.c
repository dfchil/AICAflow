/* AICAflow logo splash: the logo SVG drawn as anti-aliased triangle strips.
 * It turns into place out of the fog, drifts slightly closer, and fades out;
 * the view is a sh4zam XMTRX matrix, the timeline in splash_timeline.h.
 * AICAflow plays the sound (splash_audio.c): a flow made at build time by
 * tools/splash_sound.c starts with the first frame and runs on the ARM7 by
 * itself, through a DSP program; in the variants that follow the picture,
 * each frame also places the sound's lanes where the matrix puts them.
 *
 * tools/svg2strips.py turns the SVG into centre-line frames at build time. Each
 * frame, every stroke becomes an opaque core strip (OP list) and a one-pixel
 * alpha feather on each side (TR list). The offsets along the normals are
 * worked out per frame from the current zoom, so the feather stays one screen
 * pixel wide however close the camera is. No textures: the pulse's gradient
 * is in the vertex colours. */
#include <enDjinn/enj_enDjinn.h>
#include <sh4zam/shz_sh4zam.h>

#include <aicaflow/host.h>

#include <math.h>
#include <stdalign.h>
#include <stdio.h>

#include "splash_audio.h"
#include "splash_timeline.h"

#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

static splash_view_t view;
/* 0 = all background colour, 256 = full colour. */
static int32_t fade_q;

/* Paint order only scales z by a hair, which leaves the fog the same on
 * every layer. */
static inline float depth_z(uint16_t depth) { return view.zoom * (1.0f + 0.001f * (float)depth); }

/* pc-enDjinn draws no table fog, so there it goes into the vertex colours. */
static float fog_amount(void) {
#ifdef ENJ_TARGET_PC_ENDJINN
  return splash_fog(view.zoom);
#else
  return 0.0f;
#endif
}

/* The colours are already blended over the background, so fading is a
 * blend back towards it. */
static inline uint32_t faded(uint32_t rgb) {
  uint32_t out = 0;
  for (int shift = 0; shift <= 16; shift += 8) {
    const int32_t bg = (int32_t)((AICAFLOW_BG >> shift) & 0xffu);
    const int32_t c = (int32_t)((rgb >> shift) & 0xffu);
    out |= (uint32_t)(bg + (((c - bg) * fade_q) >> 8)) << shift;
  }
  return out;
}

static inline float px_per_unit(void) { return view.zoom * (SPLASH_WIDTH_PX / AICAFLOW_VIEW_W); }

/* XMTRX = screen centre * rotation * zoom * (-focus): logo units to screen pixels. */
static void load_view(void) {
  const float k = px_per_unit();
  shz_xmtrx_init_translation(SCREEN_CX, SCREEN_CY, 0.0f);
  shz_xmtrx_rotate_z(view.angle);
  shz_xmtrx_scale(k, k, 1.0f);
  shz_xmtrx_translate(-view.fx, -view.fy, 0.0f);
}

static inline void put_vertex(const logo_frame_t *f, float offset, float z, uint32_t argb, int last) {
  const shz_vec2_t p = shz_xmtrx_transform_point2(shz_vec2_init(f->x + f->nx * offset, f->y + f->ny * offset));
  pvr_vertex_t *v = (pvr_vertex_t *)pvr_dr_target();
  v->flags = last ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX;
  v->x = p.x * (float)ENJ_XSCALE;
  v->y = p.y;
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

static pvr_poly_hdr_t core_hdr, feather_hdr;

/* Opaque cores: from one inner edge to the other. Thin strokes at small
 * zooms have no core, only the two feathers meeting in the middle. */
static void render_cores(__unused void *data) {
  const float k = px_per_unit();
  load_view();
  put_header(&core_hdr);
  for (size_t s = 0; s < ARRAY_LEN(aicaflow_strokes); s++) {
    const logo_stroke_t *st = &aicaflow_strokes[s];
    const float inner_px = st->r * k - 0.5f;
    if (inner_px <= 0.0f) {
      continue;
    }
    const float inner = inner_px / k, z = depth_z(st->depth);
    const logo_frame_t *f = &aicaflow_frames[st->first];
    for (uint16_t i = 0; i < st->count; i++) {
      const uint32_t argb = 0xff000000u | faded(f[i].rgb);
      put_vertex(&f[i], inner, z, argb, 0);
      put_vertex(&f[i], -inner, z, argb, i + 1u == st->count);
    }
  }
}

/* Feathers: one pixel from the inner edge (alpha = coverage) to the outer
 * edge (alpha 0), on each side. A side skips the frames that turn inside the
 * stroke; the last frame is always shared, so it ends each strip. */
static void render_feathers(__unused void *data) {
  const float k = px_per_unit();
  load_view();
  put_header(&feather_hdr);
  for (size_t s = 0; s < ARRAY_LEN(aicaflow_strokes); s++) {
    const logo_stroke_t *st = &aicaflow_strokes[s];
    const float r_px = st->r * k;
    const float inner = shz_fmaxf(0.0f, r_px - 0.5f) / k, outer = (r_px + 0.5f) / k;
    const uint32_t alpha = (uint32_t)(shz_fminf(1.0f, 2.0f * r_px) * 255.0f + 0.5f) << 24;
    const float z = depth_z(st->depth);
    const logo_frame_t *f = &aicaflow_frames[st->first];
    for (int side = 1; side >= -1; side -= 2) {
      for (uint16_t i = 0; i < st->count; i++) {
        if (f[i].side == -side) {
          continue;
        }
        const int last = i + 1u == st->count;
        const uint32_t rgb = faded(f[i].rgb);
        put_vertex(&f[i], side * outer, z, rgb, 0);
        put_vertex(&f[i], side * inner, z, alpha | rgb, last);
      }
    }
  }
}

alignas(32) static const unsigned char firmware[] = {
#embed "../../../firmware/aicaflow.drv"
};
alignas(32) static const unsigned char sound_flow[] = {
#embed "../build/generated/splash.afx"
};
alignas(32) static const unsigned char sound_bank[] = {
#embed "../build/generated/splash.afb"
};

static int sound_ready;

/* Let the flow finish and the DSP ring out, then hand the AICA back. */
static void sound_unload(void) {
  const uint64_t deadline = timer_ms_gettime64() + 3000u;
  while (sound_ready && !splash_audio_ended() && timer_ms_gettime64() < deadline) {
    thd_sleep(5);
  }
  if (sound_ready) {
    thd_sleep(1200);
  }
  splash_audio_unload();
}

/* Where each of the sound's lanes is on screen this frame, through the same
 * matrix that draws the logo. */
static void sound_follow(void) {
  float screen_x[SPLASH_AUDIO_LANES];
  load_view();
  for (int lane = 0; lane < SPLASH_AUDIO_LANES; lane++) {
    float x, y;
    splash_lane_point(lane, SPLASH_AUDIO_TONE_LANES, &x, &y);
    screen_x[lane] = (shz_xmtrx_transform_point2(shz_vec2_init(x, y)).x - SCREEN_CX) / SCREEN_CX;
  }
  splash_audio_follow(screen_x, splash_fog(view.zoom));
}

static void splash_updater(__unused void *data) {
  static uint32_t frame;
  if (frame == 0 && sound_ready && splash_audio_start() != AFX_OK) {
    sound_ready = 0;
  }
  const float t = (float)frame++ / FRAME_HZ;
  if (t >= SPLASH_SECONDS) {
    enj_state_get()->flags.shut_down = 1;
  }
  view = splash_view_at(t);
  fade_q = (int32_t)(splash_fade(t) * (1.0f - fog_amount()) * 256.0f + 0.5f);
  if (sound_ready) {
    sound_follow();
  }
  enj_render_list_add(PVR_LIST_OP_POLY, render_cores, NULL);
  enj_render_list_add(PVR_LIST_TR_POLY, render_feathers, NULL);
}

/* The PVR looks fog up by 16 * log2(density * z), z being the 1/w a vertex
 * carries, clamped to at least entry 0: 16 entries an octave, linear within
 * each. With FOG_DENSITY 4 the splash's z of 0.45 to 1.04 lands on entries 14
 * to 33. Entry k stands for z = 2^(k >> 4) * (1 + (k & 15) / 16) / density;
 * the table holds linear fog over w = 1/z, from FOG_START_W (none) to
 * FOG_END_W (all background). pc-enDjinn has no fog table: fog_amount()
 * puts the fog in the vertex colours there. */
#define FOG_DENSITY 4.0f
static void fog_setup(void) {
#ifndef ENJ_TARGET_PC_ENDJINN
  float table[129];
  for (int k = 0; k <= 128; k++) {
    const float z = ldexpf(1.0f + (float)(k & 15) / 16.0f, k >> 4) / FOG_DENSITY;
    table[k] = shz_clampf((1.0f / z - FOG_START_W) / (FOG_END_W - FOG_START_W), 0.0f, 1.0f);
  }
  pvr_fog_table_color(1.0f, (float)((AICAFLOW_BG >> 16) & 0xffu) / 255.0f,
                      (float)((AICAFLOW_BG >> 8) & 0xffu) / 255.0f, (float)(AICAFLOW_BG & 0xffu) / 255.0f);
  pvr_fog_far_depth(FOG_DENSITY);
  pvr_fog_table_custom(table);
#endif
}

static void compile_header(pvr_poly_hdr_t *hdr, pvr_list_t list) {
  pvr_poly_cxt_t cxt;
  pvr_poly_cxt_col(&cxt, list); /* Gouraud-shaded vertex colours */
  cxt.gen.culling = PVR_CULLING_NONE;
  cxt.gen.fog_type = PVR_FOG_TABLE;
  pvr_poly_compile(hdr, &cxt);
}

int main(__unused int argc, __unused char **argv) {
  enj_state_init_defaults();
  enj_state_get()->video.bg_color.raw = 0xff000000u | AICAFLOW_BG;
  if (enj_state_startup() != 0) {
    ENJ_DEBUG_PRINT("enDjinn startup failed, exiting\n");
    return -1;
  }
  fog_setup();
  compile_header(&core_hdr, PVR_LIST_OP_POLY);
  compile_header(&feather_hdr, PVR_LIST_TR_POLY);
  const int sound = splash_audio_load(firmware, sizeof(firmware), sound_bank, sizeof(sound_bank),
                                      sound_flow, sizeof(sound_flow));
  sound_ready = sound == AFX_OK;
  printf("Logo splash: sound %s (%d)\n", sound_ready ? "ready" : "unavailable", sound);

  enj_mode_t splash_mode = {
      .name = "AICAflow logo splash",
      .mode_updater = splash_updater,
  };
  enj_mode_push(&splash_mode);
  enj_state_run();
  sound_unload();
  printf("Logo splash: done, sound %s\n", splash_audio_ended() ? "played to its end" : "did not finish");
  return 0;
}
