# Sound test

[Documentation](README.md)

The sound test plays one script of AICAflow calls twice: on the host backend,
which renders it to a WAV, and on the console, recorded from HDMI. It then
compares the two recordings sound by sound. A sound that plays differently on
the host shows up as a high score, with what differs: level, envelope,
spectrum, stereo balance or clipping.

## Script

A script has setup lines, run before the clock starts, then timed lines,
`<ms> <op> <args>`, in ascending time. Asset paths are relative to the
script's folder on the host and to `/pc` on the console.

| Line | Does |
| --- | --- |
| `bank NAME FILE.afb` | loads a bank |
| `flow NAME FILE.afx\|.afm BANK...` | uploads a flow, or loads a song, on the banks named |
| `dsp PRESET` | installs a DSP preset (`afx_dsp_program_preset`) as the scene program |
| `MS play LABEL FLOW [GAIN]` | activates a flow, at a gain of 0..255 (default 255) |
| `MS gain LABEL GAIN` | the newest `LABEL` instance's gain |
| `MS tempo LABEL Q8_8` | its tempo scale, 256 as authored |
| `MS stop LABEL` | stops it |
| `MS mark TEXT` | prints `TEXT`, with the time on the console |
| `MS end` | the test ends; it must be the last line |

`#` starts a comment line. Each `play` is one entry in the comparison. It ends
where the flow ends or is stopped, or at the end of the test. A looping sound
needs a `stop`, and gains low enough not to clip keep clipping out of the
comparison. Both sides stop the sound at `end`, so put it at least half a
second after the last sound, for its tail and echo.

A `play` with a gain sends the gain right after the activation, as a game
does. On the console the firmware may take the activation one pass before the
gain, so the sound's onset can start at full gain; the host never does.

```text
bank core core.afb
flow hit core/17.afx core
500 play hit hit 160
2000 stop hit
4000 end
```

## Running it

The host side is built with the host backend, the console side with KOS:

```sh
make -C driver/host afx_soundtest
source /opt/toolchains/dc/kos/environ.sh
make -C tools/soundtest
```

Put the script, named `soundtest.txt`, in a folder with its assets. Render it
on the host, then run it on the console with that folder as `/pc`, recording
the sound with enDjinn's `dctool-run`, which waits for the shared console:

```sh
driver/host/afx_soundtest DIR/soundtest.txt DIR/host.wav    # also DIR/host.json
dctool-run -m DIR -o DIR/hw --audio soundtest=tools/soundtest/bin/afx_soundtest.elf
tools/soundtest/soundtest.py compare DIR/host.json DIR/host.wav DIR/hw/soundtest-*/audio.wav
```

The comparison needs Python with numpy and scipy. It finds where the console
recording starts, then each play near where the previous one was, since the
console's clock and the capture's drift apart by a few samples a second. It
resamples a 48 kHz capture. The host's ends are read from the AICA after every
millisecond rendered, so the same script gives the same `host.json`.
`--extract DIR` writes the worst plays as WAV pairs, the host's first, to
listen to.

The tool is generalised from sm64-dc's `tools/aica/sfx_test`, which plays a
game's own sound calls through its sound layer the same way.
