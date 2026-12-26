"""Also sprach Zarathustra, bars 1-21 (the sunrise), our own sequence.

Transcribed by hand from the Eulenburg/Peters full score (IMSLP #19119,
pages 3-5).  The work is public domain; this arrangement is ours.

A reduction for General MIDI: each channel carries a section, not a single
player.  Concert pitch throughout (trumpets in C sound as written, horns in F
and clarinets are already transposed here).

usage: python3 sunrise.py out.mid
"""
import random, struct, sys

TPQ = 480
Q = TPQ
BAR = 4 * Q
S16 = Q // 4
E8 = Q // 2
T8 = BAR // 12  # timpani triplet eighths


def db(vel, gain):
    """A velocity moved by gain dB (40 log10 v/127, as AICAforge plays it)."""
    return vel * 10 ** (gain / 40)


def at(bar, tick=0):
    """Tick of a 1-based bar number plus an offset inside it."""
    return (bar - 1) * BAR + tick


def vlq(n):
    out = [n & 0x7F]
    n >>= 7
    while n:
        out.insert(0, (n & 0x7F) | 0x80)
        n >>= 7
    return bytes(out)


class Track:
    def __init__(self, name, ch=None, program=None, volume=100, pan=64):
        self.ev = []  # (tick, order, bytes)
        self.ch = ch
        self.meta(0, 3, name.encode())
        if ch is not None:
            if program is not None:
                self.raw(0, bytes([0xC0 | ch, program]))
            self.cc(0, 7, volume)
            self.cc(0, 10, pan)
            self.cc(0, 11, 127)

    def raw(self, tick, data, order=1):
        self.ev.append((tick, order, data))

    def meta(self, tick, kind, data):
        self.raw(tick, bytes([0xFF, kind]) + vlq(len(data)) + data, 0)

    def cc(self, tick, num, val):
        self.raw(tick, bytes([0xB0 | self.ch, num, max(0, min(127, int(val)))]), 0)

    def note(self, tick, length, key, vel):
        vel = max(1, min(127, int(vel)))
        self.raw(tick, bytes([0x90 | self.ch, key, vel]), 2)
        self.raw(tick + length, bytes([0x80 | self.ch, key, 0]), 1)

    def chord(self, tick, length, keys, vel):
        for k in keys:
            self.note(tick, length, k, vel)

    def ramp(self, points, step=40):
        """Expression (CC11) through (tick, value) points, linear."""
        for (t0, v0), (t1, v1) in zip(points, points[1:]):
            t = t0
            while t < t1:
                self.cc(t, 11, v0 + (v1 - v0) * (t - t0) / (t1 - t0))
                t += step
        self.cc(points[-1][0], 11, points[-1][1])

    def chunk(self):
        data, last = b"", 0
        for tick, _, ev in sorted(self.ev, key=lambda e: (e[0], e[1])):
            data += vlq(tick - last) + ev
            last = tick
        data += vlq(0) + b"\xFF\x2F\x00"
        return b"MTrk" + struct.pack(">I", len(data)) + data


# ---------------------------------------------------------------- pitches
C1, F1, G1, A1 = 24, 29, 31, 33
C2, F2, G2, A2 = 36, 41, 43, 45
B2 = 47
C3, D3, E3, F3, G3, Ab3, A3, B3 = 48, 50, 52, 53, 55, 56, 57, 59
C4, D4, Eb4, E4, F4, G4, Ab4, A4, B4 = 60, 62, 63, 64, 65, 67, 68, 69, 71
C5, D5, Eb5, E5, F5, G5, Ab5, A5, B5 = 72, 74, 75, 76, 77, 79, 80, 81, 83
C6, D6, Eb6, E6, F6, G6, A6, B6 = 84, 86, 87, 88, 89, 91, 93, 95
C7 = 96

# ------------------------------------------------- tempo: Sehr breit, immer breiter
# The pacing follows a 1973 Berlin recording: when its trumpet notes, tutti
# hits, timpani triplets and climbing tune start, measured from the audio.
# (beat from the start, seconds); constant tempo between two marks.
MARKS = [
    (0, 0.0),                                  # bar 1, the low C
    (16, 15.9), (18, 18.8), (20, 21.1),        # first call: C, G, high C
    (23.75, 25.1), (28, 30.85),                # its hit; bar 8, timpani
    (32, 35.75), (34, 38.75), (36, 41.25),     # second call
    (39.75, 45.1), (44, 50.85),                # its hit; bar 12, timpani
    (48, 55.45), (50, 57.65), (52, 60.25),     # third call
    (55.75, 64.4), (60, 69.75),                # its hit; bar 16, the climb
    (63, 73.65), (64, 75.15), (65, 76.65), (67.5, 80.05),
    (68, 80.95), (70, 83.95), (71, 85.65),     # bar 18, its A minor and G
    (72, 87.85), (80, 99.45),                  # bars 19-20, full organ; bar 21
]


def seconds(tick):
    """Time of a tick under MARKS (the last tempo goes on past the last mark)."""
    beat = tick / Q
    for (b0, s0), (b1, s1) in zip(MARKS, MARKS[1:]):
        if beat <= b1 or (b1, s1) == MARKS[-1]:
            return s0 + (beat - b0) * (s1 - s0) / (b1 - b0)


def ticks(sec):
    """The tick at a time, the inverse of seconds()."""
    for (b0, s0), (b1, s1) in zip(MARKS, MARKS[1:]):
        if sec <= s1 or (b1, s1) == MARKS[-1]:
            return round((b0 + (sec - s0) * (b1 - b0) / (s1 - s0)) * Q)


# ---------------------------------------------------------------- sections
tpt = Track("Trumpets (C)", 0, 56, 110, 70)
tpt_far = Track("Trumpets (C), first call", 14, 56, 110, 70)  # darker
hn = Track("Horns", 1, 60, 105, 50)
tbn = Track("Trombones + tuba", 2, 57, 100, 78)
fl = Track("Flutes", 3, 73, 90, 58)
ob = Track("Oboes", 4, 68, 88, 66)
cl = Track("Clarinets", 5, 71, 88, 60)
bsn = Track("Bassoons + contrabassoon", 6, 70, 92, 72)
vln = Track("Violins", 7, 48, 105, 44)
low = Track("Violas + cellos", 8, 48, 100, 84)
perc = Track("Bass drum, cymbal, triangle", 9, None, 100, 64)
cb = Track("Double basses (tremolo)", 10, 44, 105, 90)
timp = Track("Timpani", 11, 47, 112, 64)
org = Track("Organ", 12, 19, 100, 64)
bd = Track("Bass drum (gran cassa)", 13, 116, 100, 64)

# Chord voicings per section: C major, C minor, C6 (with A), F major, final C.
VOICE = {
    "C": dict(tpt=[C4, C5, E5], hn=[G3, C4, E4, G4], tbn=[C3, G3, C4],
              fl=[G5, C6, E6], ob=[G4, C5, E5], cl=[C4, E4, G4],
              bsn=[C3, G3, E4], vln=[E4, G4, C5, E5], low=[C3, G3, C4, E4]),
    "F": dict(tpt=[A4, F5, A5], hn=[F3, A3, C4, F4, A4], tbn=[F2, F3, A3, C4],
              fl=[A5, C6, F6], ob=[A4, C5, F5], cl=[C4, F4, A4],
              bsn=[F2, F3, C4], vln=[A4, C5, F5, A5], low=[F2, C3, A3, C4]),
}
VOICE["Cm"] = {k: [n - 1 if n % 12 == 4 else n for n in v] for k, v in VOICE["C"].items()}
VOICE["C6"] = dict(VOICE["C"], low=[C3, A3, C4, E4], vln=[E4, A4, C5, E5],
                   cl=[C4, E4, A4])
SECTIONS = dict(tpt=tpt, hn=hn, tbn=tbn, fl=fl, ob=ob, cl=cl, bsn=bsn, vln=vln, low=low)


# The trumpets' bank level suits their calls; in the tutti they sit this
# many dB lower.
TPT_TUTTI = -9


def tutti(tick, length, chord, vel, skip=()):
    for name, keys in VOICE[chord].items():
        if name not in skip:
            SECTIONS[name].chord(tick, length, keys, db(vel, TPT_TUTTI) if name == "tpt" else vel)


def swell(start, mid_val, end_val, length=BAR, names=SECTIONS):
    """A held chord's > p < hairpin on every section."""
    for name in names:
        SECTIONS[name].ramp([(start, 127), (start + length // 2, mid_val),
                             (start + length - S16, end_val), (start + length, 127)])


# ------------------------------------------------- bars 1-4: the low C
DRONE_END = at(15)
# The two pedal pipes start and stop apart, so their loops do not line up.
PEDAL_LAG = ticks(0.37)                            # C2 speaks 0.37 s after C1
PEDAL_EARLY = DRONE_END - ticks(seconds(DRONE_END) - 0.2)  # and stops 0.2 s before
org.note(0, DRONE_END, C1, 59)                     # pedal, p
org.note(PEDAL_LAG, DRONE_END - PEDAL_EARLY - PEDAL_LAG, C2, 59)
cb.chord(0, DRONE_END, [C2], 60)                   # tremolo, pp
bsn.note(0, DRONE_END, C2, 40)                     # contrabassoon
org.ramp([(0, 83), (at(13), 83), (at(15), 110)])
cb.ramp([(0, 28), (at(12), 28), (at(15), 115)])

# ------------------------------------------------- three trumpet calls
# Velocities of C, G and the high C: the first call grows out of pp, the
# second and third are f.
CALLS = [(5, (32, 45, 58), "C", "Cm"), (9, (99, 103, 110), "Cm", "C"),
         (13, (117, 121, 127), "C6", "F")]
for bar, (v_c, v_g, v_hi), hit, hold in CALLS:
    call = tpt_far if bar == 5 else tpt
    call.note(at(bar), 2 * Q, C4, v_c)
    call.note(at(bar, 2 * Q), 2 * Q, G4, v_g)
    call.note(at(bar + 1), 15 * S16, C5, v_hi)
    hit_at = at(bar + 1, 15 * S16)
    skip = () if bar >= 9 else ("fl",)             # flutes join at the second call
    tutti(hit_at, S16, hit, 112, skip)
    if hold == "F":                                # third call opens into F major
        tutti(at(bar + 2), BAR, "F", 112)
        swell(at(bar + 2), 92, 118)
    else:
        tutti(at(bar + 2), BAR, hold, 108, skip)
        tutti(at(bar + 3), S16, hold, 118, skip)   # the tied release, f
        swell(at(bar + 2), 52, 122)

# Trumpets 3/4 hold the C under the first two chords.
for bar in (6, 10):
    tpt.chord(at(bar), 15 * S16, [C4], db(70, TPT_TUTTI))

# ------------------------------------------------- timpani and cymbals
# Strokes per quarter in a cymbal roll; each stroke is an AICA voice that rings
# for its release, so the roll rate sets the voice count.
ROLL = 8


def roll(track, key, start, length, v0, v1, step=None):
    step = step or Q // ROLL
    n = length // step
    for i in range(n):
        track.note(start + i * step, step, key, v0 + (v1 - v0) * i / max(1, n - 1))


# Timpani rolls keep their speed in seconds, however broad the tempo: two
# sticks, each on its own recording of the stroke (keys 74 and 72 of the
# timpani, both sounding C3), never quite even in time or strength.
TIMP_ROLL_RATE = 12.0                                   # strokes per second
TIMP_ROLL_KEYS = (74, 72)
timp_rng = random.Random(1905)


def timp_roll(start, length, v0, v1):
    s0, s1 = seconds(start), seconds(start + length)
    n = int((s1 - s0) * TIMP_ROLL_RATE)
    for i in range(n):
        jitter = timp_rng.uniform(-0.012, 0.012) if i else 0
        v = v0 + (v1 - v0) * i / max(1, n - 1)
        v *= (1.04 if i % 2 == 0 else 0.96) * timp_rng.uniform(0.92, 1.08)
        t = s0 + i / TIMP_ROLL_RATE + jitter
        timp.note(ticks(t), max(1, ticks(t + 0.08) - ticks(t)), TIMP_ROLL_KEYS[i % 2], v)


def triplets(bar, v0, v1):
    for i in range(12):
        timp.note(at(bar, i * T8), T8, C3 if i % 2 == 0 else G2, v0 + (v1 - v0) * i / 11)


for bar in (7, 11):
    timp_roll(at(bar, 2 * Q), 2 * Q, 40, 85)
    triplets(bar + 1, 100, 118)
    timp.note(at(bar + 2), E8, C3, 127)
timp_roll(at(15, 2 * Q), 2 * Q, 40, 90)
timp.note(at(16), E8, C3, 127)
timp_roll(at(16, 2 * Q), 2 * Q, 45, 95)
timp.note(at(17), E8, C3, 110)
timp.note(at(17, 3 * Q), E8, C3, 95)
timp.note(at(17, 3 * Q + E8), E8, G2, 105)
timp.note(at(18), Q, G2, 110)
timp.note(at(18, 2 * Q), Q, C3, 115)
timp.note(at(18, 3 * Q), Q, G2, 120)
timp_roll(at(19), 2 * BAR, db(124, -9), db(110, -9))
timp.note(at(21), E8, C3, 127)

CRASH, RIDE, TRIANGLE = 49, 59, 81
# Bass drum on its own channel (program 116, mapped to a concert bass drum):
# two soft mallets that alternate, each striking a slightly different spot
# (one semitone apart), in loose time and never quite the same strength.
# The strokes cycle six keys, so each can ring five strokes long into the
# next ones without two notes on one key.
BD_KEYS = (36, 35, 37, 34, 38, 33)
BD_LEN = 5.0      # stroke length in strokes
BD_RATE = 7.0     # strokes per quarter
rng = random.Random(1896)


def bass_drum(start, end, v0, v1):
    step = Q / BD_RATE
    t, i = float(start), 0
    while t < end:
        v = v0 + (v1 - v0) * (t - start) / (end - start)
        v *= (1.06 if i % 2 == 0 else 0.94) * rng.uniform(0.85, 1.15)
        jitter = rng.uniform(-0.18, 0.18) * step if i else 0
        bd.note(int(t + jitter), int(step * min(BD_LEN, len(BD_KEYS) - 0.5)), BD_KEYS[i % len(BD_KEYS)], v)
        t += step * rng.uniform(0.9, 1.1)
        i += 1


bass_drum(0, at(12), 24, 26)
bass_drum(at(12), at(19), 28, 62)                  # poco a poco cresc.
bass_drum(at(19), at(21), db(105, -3), db(80, -3))
bd.note(at(21), E8, BD_KEYS[0], 120)
for bar, vel in ((7, 50), (11, 52), (15, 58), (17, 80)):
    perc.note(at(bar), Q, CRASH, vel)
perc.note(at(19), BAR, CRASH, db(124, -3))
roll(perc, RIDE, at(19), 2 * BAR, 70, 55)
roll(perc, TRIANGLE, at(19), 2 * BAR, 85, 70)
perc.note(at(21), E8, TRIANGLE, 110)

# ------------------------------------------------- bars 16-18: the climb
# The tune with its two parallel voices: (tick, length, (top, 2nd, 3rd)).
CLIMB = [
    (at(16, 0 * S16), S16, (A5, F5, C5)),
    (at(16, 1 * S16), S16, (B5, G5, D5)),
    (at(16, 2 * S16), 3 * Q - 2 * S16, (C6, A5, F5)),
    (at(16, 3 * Q), Q, (D6, Ab5, F5)),
    (at(17, 0), E8, (E6, C6, G5)),
    (at(17, E8), E8, (F6, D6, G5)),
    (at(17, Q), 2 * Q + E8, (G6, E6, C6)),
    (at(17, 3 * Q + E8), S16, (E6, C6, G5)),
    (at(17, 3 * Q + E8 + S16), S16, (F6, D6, G5)),
    (at(18, 0), 2 * Q, (G6, E6, C6)),
    (at(18, 2 * Q), Q, (A6, E6, C6)),
    (at(18, 3 * Q), Q, (B6, G6, D6)),
]
for i, (t, n, (a, b, c)) in enumerate(CLIMB):
    v = 121 + 6 * i / (len(CLIMB) - 1)             # f, cresc.
    vln.chord(t, n, [a, b], v)
    fl.chord(t, n, [a, b] if t >= at(17) else [a], v - 6)
    ob.chord(t, n, [b - 12, c - 12], v - 6)
    cl.chord(t, n, [a - 12, c - 12], v - 8)
    tpt.chord(t, n, [a - 12, b - 12], db(v, TPT_TUTTI + 4))
    hn.chord(t, n, [b - 12, c - 12, a - 24], v - 4)
    low.chord(t, n, [a - 24, c - 24], v - 4)

# Harmony under the tune: F, F minor with D, C/G with its falling arpeggio,
# C/G, A minor, G.
HARM = [
    (at(16), 3 * Q, [F3, A3, C4], [F1, F2]),
    (at(16, 3 * Q), Q, [F3, Ab3, C4], [F1, F2]),
    (at(17), Q, [G2, C3, E3], [G1, G2]),
    (at(18), 2 * Q, [G2, C3, E3], [G2]),
    (at(18, 2 * Q), Q, [A2, C3, E3], [A1, A2]),
    (at(18, 3 * Q), Q, [G2, B2, D3], [G1, G2]),
]
for t, n, keys, bass in HARM:
    tbn.chord(t, n, keys, 108)
    bsn.chord(t, n, bass, 100)
cb.chord(at(15), BAR, [F1, F2], 104)
cb.chord(at(16), BAR, [F1, F2], 110)
cb.chord(at(17), BAR, [G1, G2], 112)
cb.chord(at(18, 2 * Q), Q, [A1, A2], 116)
cb.chord(at(18, 3 * Q), Q, [G1, G2], 118)
for i, key in enumerate([G4, E4, C4, G3, E3, C3]):     # trombones + bassoons, a 3
    tbn.note(at(17, Q + i * E8), E8, key, 112)
    bsn.note(at(17, Q + i * E8), E8, key, 104)
org.chord(at(15), BAR + 2 * Q, [F1, F2], 100)          # pedal, f

# ------------------------------------------------- bar 19: C major, full organ
FINAL = dict(tpt=[C5, E5, G5, C6], hn=[G3, C4, E4, G4, C5], tbn=[C2, C3, G3, C4, E4],
             fl=[E6, G6, C7], ob=[E5, G5, C6], cl=[G4, C5, E5],
             bsn=[C2, C3, G3], vln=[C6, E6, G6, C7], low=[C3, G3, C4, E4, G4])
FINAL_VEL, LAST_VEL = 88, 94
FINAL_EXPR = 0.6                                  # -4.4 dB, held under the organ
for name, keys in FINAL.items():
    g = TPT_TUTTI if name == "tpt" else 0
    SECTIONS[name].chord(at(19), 2 * BAR, keys, db(FINAL_VEL, g))
    SECTIONS[name].chord(at(21), E8, keys, db(LAST_VEL, g))
    SECTIONS[name].ramp([(at(19), 127 * FINAL_EXPR), (at(20, 2 * Q), 100 * FINAL_EXPR), (at(21), 127 * FINAL_EXPR)])
cb.chord(at(19), 2 * BAR, [C1, C2], FINAL_VEL)
cb.chord(at(21), E8, [C1, C2], LAST_VEL)
ORGAN = [C1, C2, C3, E3, G3, C4, E4, G4, C5, E5, G5]   # volles Werk
org.cc(at(19), 11, 100)
# The organ holds the last chord on alone (fermata) after the orchestra stops.
ORGAN_HOLD = 2.3 * Q                                    # about 3.3 s at the final tempo
org.chord(at(19), 2 * BAR + int(ORGAN_HOLD), ORGAN, 127)

cond = Track("Sunrise (Strauss, Op. 30, bars 1-21)")
cond.meta(0, 0x58, bytes([4, 2, 24, 8]))
for (b0, s0), (b1, s1) in zip(MARKS, MARKS[1:]):
    cond.meta(int(b0 * Q), 0x51, round((s1 - s0) / (b1 - b0) * 1e6).to_bytes(3, "big"))
END = at(21) + int(ORGAN_HOLD) + 3 * Q                  # let the hall ring
cond.meta(END, 0x06, b"end")

tracks = [cond, tpt, tpt_far, hn, tbn, fl, ob, cl, bsn, vln, low, perc, cb, timp, org, bd]
header = b"MThd" + struct.pack(">IHHH", 6, 1, len(tracks), TPQ)
with open(sys.argv[1], "wb") as f:
    f.write(header + b"".join(t.chunk() for t in tracks))
