# Sunrise: a song that swaps banks while it plays

[Documentation](../../docs/README.md)

The opening of Richard Strauss's *Also sprach Zarathustra* (bars 1–21, "Sunrise")
for orchestra and organ, about 107 seconds long. All of its samples together
take 2.71 MB, more than fits in AICA RAM next to the firmware, the flow and a
hall reverb. The song needs them in two halves, though: many samples are only
used before the climb reaches bar 17 at 75 s, and others only after it. So the
bank is split in three:

| Bank | Holds | Resident |
| --- | --- | --- |
| `sunrise.afb` (core) | samples used on both sides of the swap | all the time |
| `sunrise.a.afb` | samples whose voices are all silent by 75.2 s | until the swap, bank slot 1 |
| `sunrise.b.afb` | samples first played at 75.6 s or later | after the swap, bank slot 2 |

The player keeps bank B in SH-4 RAM. At 75.2 s (`sunrise.swp`, in ms) it
unbinds slot 1, frees bank A, loads bank B into the space and binds it to
slot 2, while the flow plays on. On hardware the swap takes about 150 ms, which
the 0.4 s gap before B's first note covers. The song then needs core plus the
larger of A and B: about 1.97 MB instead of 2.71 MB.

## Build and run

From the repository root:

```sh
source /opt/toolchains/dc/kos/environ.sh
make -C examples/sunrise_player fetch-assets
make -C examples/sunrise_player
make -C examples/sunrise_player check
kos-tool -f -t "$DCTOOL_HOST" \
  -m "$PWD/examples/sunrise_player/cdrom/aicaflow_sunrise_player" \
  -x "$PWD/examples/sunrise_player/bin/aicaflow_sunrise_player.elf"
```

`fetch-assets` downloads about 420 MB of recordings into `sources/` and checks
each file against its SHA-256. The build needs Python 3 (standard library
only) and a host C compiler for `tools/afx_timeline.c`. The player plays the
song once and exits; its `PLAYER SWAP` lines on the console give the swap
time and how long each step took. On hardware it swaps at about 75.4 s and
loads B in about 155 ms, with 112 KB of AICA RAM to spare.

## How the banks are made

1. `sunrise.py` writes the MIDI: our own reduction of the full score, one
   channel per section.
2. `tools/iowa_cut.py` cuts single notes out of the University of Iowa
   recordings, as listed in `iowa_takes.txt`.
3. `afx_bank --oversize` builds one bank for the whole song from
   `sunrise.afbm` and the SFZ instruments in `instruments/`. It is larger than
   AICA RAM, which is fine: it is never loaded as it is.
4. `afx_profile` adds the hall (the program in `code/hall.h`, made by
   `tools/hallgen.py`).
5. `tools/bank_swap.py fades` gives the notes keyed off just before the swap a
   shorter release, so they are silent by 75.18 s and their samples can go to
   bank A instead of the core.
6. `tools/bank_swap.py split` sorts the samples into core, A and B from the
   flow's note timeline (`tools/afx_timeline`), and `bank_swap.py banks` cuts
   A and B out of the full bank.
7. `afx_bank --merge --shared A --shared B` writes the core bank and points
   the flow's notes at the right slot.

To try the swap on another song, run `bank_swap.py split TIMELINE NAMES.afi
auto GAP OUT.json`: it searches for the swap time that saves the most RAM.

## Sources and licences

- The score is public domain (Strauss, 1896). The MIDI arrangement in
  `sunrise.py` was transcribed for this example. Its tempo follows the
  pacing of a 1973 recording by the Berliner Philharmoniker under Herbert
  von Karajan: the times at which its trumpet notes, tutti chords, timpani
  and climbing tune start, measured from the audio. Nothing else is taken
  from the recording.
- [VSCO 2 Community Edition](https://github.com/sgossner/VSCO-2-CE), CC0:
  trombones, flutes, oboes, bassoons, violins, double basses, timpani, organ,
  bass drum and cymbals. The `instruments/vsco` SFZ files are VSCO's own with
  softer attacks and releases. The timpani file also puts the second take of
  the C3 stroke on its own key, so a roll alternates two recordings.
- [University of Iowa Musical Instrument Samples](https://theremin.music.uiowa.edu/MIS.html),
  free to use without restrictions: trumpets, horns, clarinets, cellos and
  violas.
