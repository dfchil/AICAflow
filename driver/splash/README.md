# AICAflow splash screen

[Documentation](../../docs/README.md)

`libaicaflow_splash.a` plays the AICAflow splash in any KOS program that uses
AICAflow:

- **Picture:** the logo turns in out of the fog as anti-aliased vector strips.
- **Sound:** a pulse, struck in an accelerating train, rings the AICA's DSP
  into a chord.

It runs about 7.7 s with the sound's tail, or 0.5 s more after START or A.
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

A program with a frame loop of its own drives the splash itself:

| Call | When |
| --- | --- |
| `afx_splash_begin(&options)` | Once. |
| `afx_splash_update(seconds)` | Each frame. Returns false once the splash is over. |
| `afx_splash_draw_opaque()` | Inside the open opaque list. |
| `afx_splash_draw_translucent()` | Inside the open translucent list. |
| `afx_splash_skip()` | To fade out now. |
| `afx_splash_end()` | Once update has returned false. |

Clear the screen to `afx_splash_background()`.

Before the splash:

- **PVR:** initialised with the opaque and translucent lists. The defaults do.
- **AICAflow:** initialised, for the sound. With `.sound = false` the splash
  plays silently.
- **Assets:** none loaded yet. The splash installs its own DSP program, bank
  and flow. By the time `afx_splash_run` or `afx_splash_end` returns, it has
  freed them and turned the DSP off. Run it before installing a DSP scene or
  loading the program's own assets.

The splash also:

- uses the PVR's table fog and sets the fog table and colour. A program that
  uses table fog itself sets them again afterwards;
- draws at z from about 0.4 to 1.1, centred on `vid_mode`'s resolution;
- leaves XMTRX as it found it.

## How it draws

`tools/svg2strips.py` reads `docs/img/aicaflow.svg` and turns each stroke, and
each filled dot, into frames along its centre line. A frame is a point, a
normal and a colour. The colour is the dark-mode palette blended over the
background, and the pulse's gradient is evaluated per frame.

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
16 × log2(density × z), so the density (4) puts the splash's z on entries 14
to 33.

## The sound

`tools/splash_sound.c` writes the bank and flow with AICAforge's event
compiler, `afx_c_compile_events`, as `afx_demo_assets` does.

- **Bank:** a looped single-cycle soft sawtooth and a 64-frame sinc pulse
  (672 bytes).
- **Pulse:** the sinc pulse, cut off at 2.5 kHz, struck 18 times from 0.3 s
  with gaps shrinking by 15% each time. The series converges on the landing
  at 3.6 s, where it strikes once more at full strength. Early strikes are
  quieter and an octave down. Each one sends to MIXS1.
- **Bloom** (the other sounds below): 32 voices start on one note near middle
  C and glide out into a wide F major add-9 chord across five octaves, through
  a large room.
- **Lanes:** every flow carries a lane map. Each chord tone's pair of voices
  is one lane, and the pulse is lane 16.

The DSP program for the pulse is `resonator_room` in `src/splash_audio.c`:

- the small room on MIXS0, steps 0–71;
- three damped feedback combs on MIXS1, one per chord tone: F2, C3 and A3.
  Each comb's delay is one period of its tone, and a one-pole low-pass in the
  loop darkens the ring. Each loop gain is set for about 7 s of ring;
- the comb outputs, which feed the room's input and go to both outputs, C3
  to the left and A3 to the right.

Almost everything heard is made by the DSP from one 128-byte pulse.

Note: MASA, the field that picks a MADRS address, is five bits. The combs use
MADRS 12–17, past the room's 0–11.

## Generated files

The library builds from files committed in `generated/`:

- `aicaflow_logo.h`, the strips;
- `splash_assets.c` and `.h`, the bank and flow as C arrays, with
  `SPLASH_SOUND_FOLLOW` and `SPLASH_SOUND_PULSE` saying which sound they are.

`make assets` makes them again. It needs `python3`, a host C compiler
(`HOST_CC`, default `cc`) and the AICAforge sources (`make dependencies` in
the repository root). Its options pick the sound:

```sh
make -C driver/splash assets SPLASH_SOUND=bloom SPLASH_FOLLOW=1
```

| `SPLASH_SOUND` | What plays |
| --- | --- |
| `pulse` (default) | The pulse train rung by the resonators. |
| `bloom` | The bloom through a large room. |
| `bloom_pulse` | Both: the bloom grows out of the ringing pulses. |

With `SPLASH_FOLLOW=1` the picture steers the sound each frame through lane
modifiers, one `afx_instance_lanes_set` per modifier, sent only when it
changes. Each lane has a point in the logo: the chord's tones along its
middle, bass at the centre and higher tones further out on alternating sides,
and the pulse in the chip. The view transform that draws the logo also places
these points on screen:

- **Pan** follows each point across the screen: mono while the logo stands
  on end, opening up as it turns flat.
- **Level and reverb send** follow the fog. Far away the sound is up to
  12 dB quieter and has up to 12 dB more reverb.

`LOGO_MAX_PX_PER_UNIT` in the Makefile sets how finely curves are flattened.
It must cover `SPLASH_MAX_ZOOM` in `src/splash_timeline.h`.

To hear the generated flow on its own, through the host renderer:

```sh
make -C driver/host afx_render
driver/host/afx_render -s 7 --room 22936,11464,320 \
    driver/splash/build/host/splash.afb driver/splash/build/host/splash.afx splash.wav
```
