# AICAflow splash screen

[Documentation](../../docs/README.md)

`libaicaflow_splash.a` plays the AICAflow splash in any KOS program that uses
AICAflow:

- **Picture:** the chip turns in out of the fog and comes close, then the
  camera pulls back to the logo, "AICA" now beside the chip, and "flow"
  fades in with the fanfare's last chord. It is drawn as anti-aliased vector
  strips.
- **Sound:** a short fanfare that spells the name in notes, A–C–A, and lands
  on a chord that rings through the DSP's resonators.

It runs about 5.5 s with the sound's tail, or until 0.5 s after START or A.
It can also stay up while the program loads behind it.
It needs only KOS and AICAflow: no enDjinn, textures or files.

```sh
source /opt/toolchains/dc/kos/environ.sh
make -C driver/splash
```

Add `driver/splash/include` to the include path. Link
`driver/splash/libaicaflow_splash.a` before `driver/sh4/libaicaflow_host.a`.
[`examples/logo_splash`](../../examples/logo_splash/README.md) is a complete
program.

## Use

```c
#include <aicaflow/splash.h>

pvr_init_defaults();
afx_init(firmware, sizeof(firmware));
afx_splash_options_t options = AFX_SPLASH_DEFAULTS;
afx_splash_run(&options);
/* ... then the program installs its own DSP scene and loads its assets */
```

`afx_splash_run` owns the screen until the splash is over. It draws a PVR
scene a frame, and START or A on any controller skips it (`.skippable`).

`.background` is the background colour, 0xRRGGBB: the screen, the fog and
the colour the logo fades in from and out to. `AFX_SPLASH_DEFAULTS` sets a
deep navy, `AFX_SPLASH_NAVY` (0x181c30). The logo is light, so any dark
colour suits it; a program that starts on black can set `.background = 0`.

The splash draws in whatever colour depth the program uses and never changes
it. In 16-bit modes the PVR dithers, but a colour RGB565 holds exactly (red
and blue multiples of 8, green a multiple of 4) stays flat. The navy, black
and the logo's solid white and orange are such colours, so only the fades,
the fog, the gradient and the one-pixel edges dither. Another background
dithers in 16-bit.

Called before the program starts the PVR, `afx_splash_run` starts it itself
in the program's video mode and shuts it down again before it returns; the
program then calls `pvr_init` as usual. Called with the PVR running, it draws
into it, as the per-frame calls always do.

A program with a frame loop of its own drives the splash itself:

| Call | When |
| --- | --- |
| `afx_splash_begin(&options)` | Once. |
| `afx_splash_update(seconds)` | Each frame. Returns false once the splash is over. |
| `afx_splash_draw_opaque()` | Inside the open opaque list. |
| `afx_splash_draw_translucent()` | Inside the open translucent list. |
| `afx_splash_skip()` | To fade out now. |
| `afx_splash_end()` | Once update has returned false. |

Clear the screen to `afx_splash_background()`, the options' background.

Before the splash:

- **PVR:** initialised with the opaque and translucent lists (the defaults
  do), except for `afx_splash_run`, which starts its own when there is none.
- **AICAflow:** initialised, for the sound. With `.sound = false` the splash
  plays silently.
- **DSP:** the splash installs its own DSP program, bank and flow. By the
  time `afx_splash_run` or `afx_splash_end` returns, it has turned the DSP
  off and freed its ring, and freed the bank and flow; after a skip, which
  stops the flow, AICAflow frees those as it recycles the flow's instance.
  Install the program's own DSP scene afterwards.

## Loading behind the splash

Another thread can load while the splash plays. Set `.ready` to a function
that says when the loading is done:

```c
static atomic_bool loaded;
static bool is_loaded(void *user) { (void)user; return loaded; }
static void *load(void *arg) { /* read files, load textures */ loaded = true; return NULL; }

kthread_t *loader = thd_create(0, load, NULL);
afx_splash_options_t options = AFX_SPLASH_DEFAULTS;
options.ready = is_loaded;
afx_splash_run(&options);
thd_join(loader, NULL);
/* now upload the banks and flows the thread read, and install the DSP scene */
```

- **Waiting:** once the logo has landed and is about to fade out (3.6 s),
  the splash asks `ready` every frame. It holds the logo there until `ready`
  returns true, then fades out. A program that is ready sooner sees the
  normal splash.
- **Skipping:** a skip fades out as soon as `ready` is true.
- **Textures:** only if the program started its PVR before the splash. With
  the splash's own PVR the thread reads files into memory and the program
  uploads its textures after its own `pvr_init`.
- **What the thread may load:** files and textures, but nothing from
  AICAflow until the splash is over: no banks, flows, scenes or DSP programs.
  The thread can read them into memory and the program uploads them after.
- **Textures:** uploads through the store queues wait for the end of each
  splash frame. KOS holds the store queues from `pvr_scene_begin` to
  `pvr_scene_finish`.

## Other effects

The splash also:

- uses the PVR's table fog and sets the fog table and colour. A program that
  uses table fog itself sets them again afterwards;
- draws at z from about 0.5 to 3.7, centred on `vid_mode`'s resolution, with or without FSAA;
- leaves XMTRX as it found it.

## How it draws

`tools/svg2strips.py` reads `docs/img/aicaflow.svg` and turns each stroke, and
each filled dot, into frames along its centre line. A frame is a point, a
normal and a colour. The colour is the dark-mode palette with the stroke's
opacity as alpha, and the pulse's gradient is evaluated per frame. The
splash blends each vertex over the chosen background as it draws, in the
same step as the fade.

Each frame the splash loads a 2D view transform into XMTRX with KOS's
`mat_load`: screen centre × rotation × zoom × (−focus). It offsets every
centre-line frame along its normal and transforms it with one FTRV
(`mat_trans_single3_nodiv`). Each stroke becomes three Gouraud triangle
strips:

- an opaque core in the opaque list;
- a one-pixel feather on each side in the translucent list. Its alpha runs from
  the stroke's coverage at the inner edge to 0 at the outer edge.

The offsets are worked out from the current zoom, so the feather stays one
screen pixel wide at any size and the edges stay smooth without FSAA. Round
caps and sharp round joins come from turning the cross-section around the
point inside the same strips. All strips in a list share one header.

The fog is the PVR's table fog in the background colour. A vertex's z is the
zoom, and the splash fills the 129-entry table itself, so the logo is faint
while it is small and clear once it is close. The PVR looks the table up by
16 × log2(density × z), so the density (4) puts the splash's z on entries 16
to 62.

## The sound

The sound is a short fanfare that spells the name. A and C, the name's note
letters, are the third and fifth of F major, the chord the logo lands on.
`tools/splash_sound.c` writes it as a bank and flow with AICAforge's event
compiler, `afx_c_compile_events`, as `afx_demo_assets` does.

| Time | What plays |
| --- | --- |
| 0–1.2 s | **The bloom:** 16 voices start in unison on middle C and glide out into the chord, spreading across the stereo field and swelling as their filters open. Under them a pulse train speeds up, its gaps shrinking by 18% each time. |
| 1.2 s | The train's last strike rings the DSP's resonators softly. |
| 1.2–1.7 s | **The motif:** A–C–A in brass, each note panned towards its letter. A note is a detuned pair and the octave below; it scoops up into pitch over 24 ms while its filter opens. |
| 1.7–2.0 s | **"flow":** an arpeggio up the chord, left to right, then a breath. |
| 2.0 s | **The landing**, with the logo, as "flow" fades in: the chord with a ninth in 22 brass voices, and a boom falling an octave and a fifth into F0. Both are sent softly into the resonators. |
| 2.0–3.9 s | The chord darkens and rings out while the logo holds and fades. |

All of it is NOTE, PATCH and KEYOFF events on raw AICA register words: pitch
glides, filter envelopes, pan, levels and DSP sends, played by the ARM7 from
the flow by itself. It uses 57 channels; the SH4 starts it and, on a skip,
fades it out.

- **Bank:** a looped single-cycle soft sawtooth and a 64-frame sinc pulse
  (672 bytes). The bloom and the brass are the sawtooth, through different
  filter envelopes.
- **Flow:** 2412 events, 21 KB.

The DSP program is `splash_resonator_room` in `src/splash_dsp.c`:

- the small room on MIXS0, steps 0–71;
- three damped feedback combs on MIXS1, one per chord tone: F2, C3 and A3.
  Each comb's delay is one period of its tone, and a one-pole low-pass in the
  loop darkens the ring. Each loop gain is set for about 2.5 s of ring;
- the comb outputs, which feed the room's input and go to both outputs, C3
  to the left and A3 to the right.

The landing's brass goes to MIXS1 at IMXL 6, about −27 dB. Its notes are the
combs' tunings, so even that soft send makes them ring with the chord, like
sympathetic strings.

Note: MASA, the field that picks a MADRS address, is five bits. The combs use
MADRS 12–17, past the room's 0–11.

## The sound player

The splash plays its fanfare with the library's sound player,
`<aicaflow/splash_sound.h>`, and a program's own splash can play its sound
the same way: a generated bank and flow, played once through the room and
resonators above, tuned by an `afx_splash_resonators_t`.

```c
#include <aicaflow/splash_sound.h>

static const afx_splash_resonators_t room = {
    .room_feedback = 26200, .room_damping = 5000, .room_wet = 1.5,
    .hz = {146.83, 220.0, 293.66}, .left = {0.5, 0.6, 0.3}, .right = {0.5, 0.3, 0.6},
    .damp = 0.8, .ring_seconds = 2.6, .input = 0.4, .to_room = 0.3,
};
static const afx_splash_sound_t sound = {bank, sizeof(bank), flow, sizeof(flow), &room};

if (afx_splash_sound_load(&sound) != AFX_OK) {
  afx_splash_sound_unload();
}
afx_splash_sound_start();
/* each frame: afx_splash_sound_ended(), afx_splash_sound_gain() for a fade */
afx_splash_sound_unload();
```

AICAflow must be initialised. Loading installs the DSP program; unloading
turns the DSP off and frees its ring, the bank and the flow, so install the
program's own DSP scene afterwards. One sound plays at a time, and not while
the AICAflow splash does. `tools/embed_assets.py --prefix NAME` writes a
bank and flow as the 32-byte-aligned arrays the player needs.

[enDjinn's splash screen](../../dependencies/enDjinn/docs/splash.md) plays
its lamp engine's sound this way; that sound, its generator and its arrays
are in enDjinn.

## Generated files

The library builds from files committed in `generated/`:

- `aicaflow_logo.h`, the strips;
- `splash_assets.c` and `.h`, the bank and flow as C arrays.

`make assets` makes them again. It needs `python3`, a host C compiler
(`HOST_CC`, default `cc`) and the AICAforge sources (`make dependencies` in
the repository root).

`LOGO_MAX_PX_PER_UNIT` in the Makefile sets how finely curves are flattened.
It must cover `SPLASH_MAX_ZOOM` in `src/splash_timeline.h`. The chip, the
strokes left of `LOGO_MARK_RIGHT`, is flattened for its own close-up:
`LOGO_MARK_MAX_PX_PER_UNIT` must cover `SPLASH_MARK_MAX_ZOOM`. "flow", the
strokes right of `LOGO_WORD_LEFT`, fades in by itself.

To hear the generated flow on its own through the host renderer, with a
plain room instead of the resonators:

```sh
make -C driver/host afx_render
driver/host/afx_render -s 5 --room 22936,11464,320 \
    driver/splash/build/host/splash.afb driver/splash/build/host/splash.afx splash.wav
```
