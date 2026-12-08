# Logo splash

[Documentation](../../docs/README.md)

The AICAflow logo drawn from its SVG as vectors, with a sound AICAflow plays.
The logo starts small, a quarter turn counter-clockwise and deep in fog, and
turns into place as it comes closer (3.6 s). It then drifts slightly closer
and fades out, 6.2 s in all. The sound starts with the first frame. After the
DSP has rung out, `main` returns. The example uses no textures, files or
controller input.

```sh
source /opt/toolchains/dc/kos/environ.sh
make -C examples/logo_splash
```

Load `examples/logo_splash/bin/logo_splash.elf` with the normal Dreamcast
loader. `ENJ_TARGET=pc-endjinn make -C examples/logo_splash` builds the same
program for a PC.

## How it draws

At build time `tools/svg2strips.py` reads `docs/img/aicaflow.svg` and turns each
stroke, and each filled dot, into frames along its centre line. A frame is a
point, a normal and a colour. The colour is the dark-mode palette blended over
the background, and the pulse's gradient is evaluated per frame.

Each video frame, the program builds a view matrix in sh4zam's XMTRX:
screen centre × rotation × zoom × (−focus). It offsets every centre-line frame
along its normal and transforms it with one FTRV. Each stroke becomes three
Gouraud triangle strips:

- an opaque core in the opaque list;
- a one-pixel feather on each side in the translucent list. Its alpha runs from
  the stroke's coverage at the inner edge to 0 at the outer edge.

The offsets are worked out from the current zoom, so the feather stays one
screen pixel wide at any size and the edges stay smooth without FSAA. Round
caps and sharp round joins come from turning the cross-section around the
point inside the same strips. All strips in a list share one header.

`LOGO_MAX_PX_PER_UNIT` in `local.cfg.mk` sets how finely curves are
flattened. It must cover `SPLASH_MAX_ZOOM` in `code/splash_timeline.h`.

The fog is the PVR's table fog in the background colour. A vertex's z is the
zoom, and the program fills the 129-entry table itself, so the logo is faint
while it is small and clear once it is close. The PVR looks the table up by
16 × log2(density × z), so the density (4) puts the splash's z on entries 14
to 33. pc-enDjinn has no fog table; there the fog goes into the vertex
colours.

## The sound

`SPLASH_SOUND` picks the sound at build time, and `SPLASH_FOLLOW=1` lets the
picture steer it:

```sh
make -C examples/logo_splash SPLASH_SOUND=bloom SPLASH_FOLLOW=1
```

| `SPLASH_SOUND` | What plays |
| --- | --- |
| `pulse` (default) | The logo's pulse, struck in an accelerating train, rung by three DSP resonators tuned to the chord. |
| `bloom` | 32 voices on one note swell and glide out into a wide chord, through a large room. |
| `bloom_pulse` | Both: the bloom grows out of the ringing pulses. |

At build time `tools/splash_sound.c` writes `splash.afb` and `splash.afx` with
AICAforge's event compiler, `afx_c_compile_events`, as `afx_demo_assets`
does.

- **Bank:** a looped single-cycle soft sawtooth and a 64-frame sinc pulse
  (672 bytes).
- **Bloom:** NOTE, PATCH and KEYOFF events on raw AICA register words.
  - 32 voices start on one note near middle C and swell in over 3 s.
  - From about 0.7 s to 3.3 s they glide, every 8 ms, to a wide F major add-9
    chord across five octaves. Each chord note is a detuned pair.
  - Without `SPLASH_FOLLOW` their pan spreads with the glide: low notes near the centre,
    higher ones further out on alternating sides.
  - Each voice's filter envelope opens from 250 Hz to 6.5 kHz as the chord
    forms. A slow pitch LFO makes the pairs shimmer.
  - The key-offs let the chord ring out with the fade-out.
- **Pulse:** the sinc pulse, cut off at 2.5 kHz, struck 18 times from 0.3 s
  with gaps shrinking by 15% each time. The series converges on the landing
  at 3.6 s, where it strikes once more at full strength. Early strikes are
  quieter and an octave down. Each one sends to MIXS1.
- **Lanes:** every flow carries a lane map. Each chord tone's pair of voices
  is one lane, and the pulse is lane 16.

### The DSP

`bloom` uses `afx_dsp_program_room` (large) on MIXS0.

`pulse` and `bloom_pulse` use a program of their own (`resonator_room` in
`code/splash_audio.c`):

- the small room on MIXS0, steps 0–71;
- three damped feedback combs on MIXS1, one per chord tone: F2, C3 and A3.
  Each comb's delay is one period of its tone, and a one-pole low-pass in the
  loop darkens the ring. Each loop gain is set for about 7 s of ring;
- the comb outputs, which feed the room's input and go to both outputs, C3
  to the left and A3 to the right.

Almost everything heard is made by the DSP from one 128-byte pulse.

Note: MASA, the field that picks a MADRS address, is five bits. The combs use
MADRS 12–17, past the room's 0–11.

### Following the picture

With `SPLASH_FOLLOW=1` the SH4 steers the flow each frame through
lane modifiers, one `afx_instance_lanes_set` per modifier, sent only when it
changes. Each lane has a point in the logo:

- The chord's tones lie along its middle, bass at the centre and higher
  tones further out on alternating sides.
- The pulse is where the logo draws it, in the chip.

The view matrix that draws the logo also places these points on screen, so:

- **Pan** follows each point across the screen: mono while the logo stands
  on end, opening up as it turns flat.
- **Level and reverb send** follow the fog. Far away the sound is up to
  12 dB quieter and has up to 12 dB more reverb.

The flow then authors no pan movement for the bloom, only a step either side
for each detuned pair. The pulse's first strikes are louder, since distance
now brings them down, and its dry tick is louder too, so it can be heard
moving. The ring itself stays put: the DSP's output mix is fixed when the
program is uploaded.

To hear the flow on its own, without the picture's steering:

```sh
make -C ../../driver/host afx_render
../../driver/host/afx_render -s 7 --room 22936,11464,320 \
    build/generated/splash.afb build/generated/splash.afx splash.wav
```

## Dependencies

- `dependencies/enDjinn` for the video loop and render lists.
- `dependencies/sh4zam` for the matrix maths (`make dependencies` initialises
  it). The Dreamcast build uses only its inline headers. The PC build also
  compiles its software XMTRX.
- `dependencies/AICAforge` sources for the sound generator. `make
  dependencies` in the repository root sets it up.
- `python3` to generate the strips from the SVG, and a host C compiler
  (`HOST_CC`, default `cc`) for the sound generator.
