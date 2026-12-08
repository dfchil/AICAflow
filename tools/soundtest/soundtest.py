#!/usr/bin/env python3
"""Compares two recordings of one afx_soundtest script, sound by sound (docs/soundtest.md).

  soundtest.py compare host.json host.wav console.wav [--top N] [--json out.json] [--extract DIR]

host.json and host.wav come from the host side (afx_soundtest script.txt host.wav); console.wav is
the console's run, recorded from HDMI (dctool-run --audio). Each play in host.json is looked for in
the console recording, then the two are compared in level, envelope, spectrum, stereo balance and
clipping. The worst plays are listed first.

Generalised from sm64-dc's tools/aica/sfx_test.py. Needs numpy and scipy.
"""
import argparse
import json
import sys

RATE = 44100


def read_wav(path, channels=None):
    """Stereo float samples at 44.1 kHz (an HDMI capture's 48 kHz resampled); channels picks two of
    a capture's four."""
    import wave
    import numpy as np
    w = wave.open(path)
    n, rate, width = w.getnchannels(), w.getframerate(), w.getsampwidth()
    raw = w.readframes(w.getnframes())
    dtype = {2: '<i2', 4: '<i4'}[width]
    x = np.frombuffer(raw, dtype).astype(np.float64).reshape(-1, n)
    if width == 4:
        x /= 65536.0
    x = x[:, list(channels) if channels else [0, 1 if n > 1 else 0]]
    if rate != RATE:
        from math import gcd
        from scipy.signal import resample_poly
        g = gcd(RATE, rate)
        x = resample_poly(x, RATE // g, rate // g, axis=0)
    return x


def envelope_db(x, hop=441):
    """10 ms RMS of a mono signal, in dB re full scale (floor -90)."""
    import numpy as np
    n = len(x) // hop
    e = np.sqrt(np.mean(x[:n * hop].reshape(n, hop) ** 2, axis=1) + 1e-12)
    return 20 * np.log10(np.maximum(e / 32768.0, 10 ** -4.5))


def best_lag(a, b, lo, hi, guess):
    """The lag in [lo, hi] at which b[lag:] matches a, near guess, and the normalised correlation
    there."""
    import numpy as np
    from scipy.signal import fftconvolve
    if hi < lo:
        return 0, 0.0
    seg = b[max(lo, 0):max(lo, 0) + len(a) + (hi - lo)]
    if lo < 0:
        seg = np.concatenate([np.zeros(-lo), seg])
    if len(seg) < len(a) + (hi - lo):
        seg = np.concatenate([seg, np.zeros(len(a) + (hi - lo) - len(seg))])
    c = fftconvolve(seg, a[::-1], mode='valid')
    energy = np.convolve(seg ** 2, np.ones(len(a)), mode='valid')
    corr = c / np.sqrt(np.dot(a, a) * np.maximum(energy, 1e-9))
    # Not the least squared difference: when b is louder, that prefers a later, decayed part of
    # the sound whose level matches a's. Not simply the best correlation either, which can be the
    # sound's echo or an earlier play of the same sound. The correlation's peaks that come close to
    # the best are candidates; start at the one nearest the guess, then climb along neighbouring
    # peaks under 25 ms apart while the correlation rises: a steady tone's cycles rise towards the
    # true lag, while a separate play of the sound sits behind a dip. (sm64-dc's review.)
    peak = np.r_[False, (corr[1:-1] >= corr[:-2]) & (corr[1:-1] >= corr[2:]), False]
    cand = np.flatnonzero(peak & (corr >= corr.max() - 0.005))
    if len(cand) == 0:
        k = int(np.argmax(corr))
        return lo + k, float(corr[k])
    i = int(np.argmin(np.abs(cand - (guess - lo))))
    near = RATE * 25 // 1000
    while True:
        best = i
        for j in (i - 1, i + 1):
            if 0 <= j < len(cand) and abs(int(cand[j]) - int(cand[i])) < near and corr[cand[j]] > corr[cand[best]]:
                best = j
        if best == i:
            break
        i = best
    k = int(cand[i])
    return lo + k, float(corr[k])


def band_db(x):
    """Third-octave band energies (dB) of a mono signal, 50 Hz to 20 kHz."""
    import numpy as np
    spec = np.abs(np.fft.rfft(x * np.hanning(len(x)))) ** 2
    freqs = np.fft.rfftfreq(len(x), 1 / float(RATE))
    edges = 50 * 2 ** (np.arange(0, 29) / 3.0)
    out = []
    for lo, hi in zip(edges[:-1], edges[1:]):
        m = (freqs >= lo) & (freqs < hi)
        out.append(10 * np.log10(spec[m].sum() + 1e-6) if m.any() else -60.0)
    return np.array(out)


def start_offset(am, bm, search_s):
    """Where b's recording of the script starts, in samples after a's start: the two envelopes
    (64-sample steps) matched over a's first minute, b up to search_s seconds late."""
    import numpy as np
    from scipy.signal import fftconvolve
    hop = 64
    head = am[: 60 * RATE]
    ea = np.abs(head)[: len(head) // hop * hop].reshape(-1, hop).mean(axis=1)
    tail = bm[: int((60 + search_s) * RATE)]
    eb = np.abs(tail)[: len(tail) // hop * hop].reshape(-1, hop).mean(axis=1)
    ea, eb = ea - ea.mean(), eb - eb.mean()
    c = fftconvolve(eb, ea[::-1], mode='full')[len(ea) - 1:]
    span = min(len(c), int(search_s * RATE / hop))
    return int(np.argmax(c[:span])) * hop


def compare(args):
    import numpy as np
    info = json.load(open(args.slots))
    if info.get('rate', RATE) != RATE:
        sys.exit('soundtest: the host rendered at %s Hz, not %d' % (info['rate'], RATE))
    slots = info['slots']
    a = read_wav(args.a)
    b = read_wav(args.b, [int(c) for c in args.b_channels.split(',')] if args.b_channels else None)
    am, bm = a.sum(axis=1), b.sum(axis=1)
    tail = int(args.tail * RATE)

    offset = start_offset(am, bm, args.start_search) if args.offset is None else int(args.offset * RATE)
    print('b starts %.3f s after a' % (offset / float(RATE)))
    # Each play is found on its own, near where the last one was: the console's clock and the
    # capture's drift apart by a few samples a second.
    window = int(args.search * RATE)
    rows = []
    for s in slots:
        s0, s1 = s['start'], s['end'] + tail
        ra = a[s0:s1]
        row = dict(label=s['label'], flow=s['flow'], ended_by=s['ended_by'],
                   seconds=round((s['end'] - s['start']) / float(RATE), 2), at=round(s0 / float(RATE), 2))
        if len(ra) == 0 or np.abs(am[s0:s1]).max() < 33:   # -60 dB
            row['missing'] = 'silent in a'
            rows.append(row)
            continue
        # Matched on the play alone, up to two 10 ms steps past its end: with its whole tail, a
        # shift would reach the next sound.
        ref = am[s0:min(s['end'] + 882, len(am))]
        fine, corr = best_lag(ref, bm, s0 + offset - window, s0 + offset + window, s0 + offset)
        offset = fine - s0
        rb = b[fine:fine + len(ra)]
        if len(rb) < len(ra):
            rb = np.concatenate([rb, np.zeros((len(ra) - len(rb), 2))])
        ma, mb = ra.sum(axis=1), rb.sum(axis=1)
        rms = lambda x: 20 * np.log10(np.sqrt(np.mean(x ** 2)) / 32768.0 + 1e-9)
        ea, eb = envelope_db(ma), envelope_db(mb)
        loud = (ea > ea.max() - 40) | (eb > eb.max() - 40)
        ba, bb = band_db(ma), band_db(mb)
        strong = ba > ba.max() - 40
        level = rms(mb) - rms(ma)
        bal = lambda x: 10 * np.log10((np.sum(x[:, 0] ** 2) + 1) / (np.sum(x[:, 1] ** 2) + 1))
        row.update(at_b=round(fine / float(RATE), 3), corr=round(corr, 3), level_db=round(level, 2),
                   env_db=round(float(np.mean(np.abs((eb - ea)[loud] - level))), 2) if loud.any() else 0.0,
                   spec_db=round(float(np.mean(np.abs((bb - ba)[strong] - level))), 2) if strong.any() else 0.0,
                   balance_db=round(bal(rb) - bal(ra), 2),
                   peak_a=round(20 * np.log10(np.abs(ra).max() / 32768.0 + 1e-9), 2),
                   peak_b=round(20 * np.log10(np.abs(rb).max() / 32768.0 + 1e-9), 2),
                   clip_a=int((np.abs(ra) >= 32767).sum()), clip_b=int((np.abs(rb) >= 32767).sum()))
        row['score'] = round(row['spec_db'] + row['env_db'] + abs(level) + abs(row['balance_db']) / 2
                             + 4 * (1 - max(corr, 0)), 2)
        rows.append(row)
        if args.extract:
            row['_a'], row['_b'] = ra, rb
    good = sorted((r for r in rows if 'score' in r), key=lambda r: -r['score'])
    cols = ['score', 'corr', 'level_db', 'env_db', 'spec_db', 'balance_db', 'peak_a', 'peak_b', 'clip_a', 'clip_b']
    print('%-16s %-16s %6s %7s' % ('label', 'flow', 'sec', 'at(s)') + ''.join('%11s' % c for c in cols))
    for r in good[: args.top]:
        print('%-16s %-16s %6.2f %7.2f' % (r['label'][:16], r['flow'][:16], r['seconds'], r['at'])
              + ''.join('%11s' % r[c] for c in cols))
    if good:
        med = lambda c: float(np.median([r[c] for r in good]))
        print('%d plays; median score %.2f corr %.3f level %+.2f dB env %.2f spec %.2f; clipped plays a %d b %d; '
              'silent in a: %d' % (len(good), med('score'), med('corr'), med('level_db'), med('env_db'),
                                   med('spec_db'), sum(r['clip_a'] > 0 for r in good),
                                   sum(r['clip_b'] > 0 for r in good), len(rows) - len(good)))
    else:
        print('no play was heard in a')
    if args.json:
        json.dump([{k: v for k, v in r.items() if not k.startswith('_')} for r in rows], open(args.json, 'w'),
                  indent=1)
    if args.extract:
        import os
        import wave
        os.makedirs(args.extract, exist_ok=True)
        for rank, r in enumerate(good[: args.top]):
            gap = np.zeros((RATE // 2, 2))
            pair = np.clip(np.concatenate([r['_a'], gap, r['_b']]), -32768, 32767).astype('<i2')
            w = wave.open(os.path.join(args.extract, '%02d_%s.wav' % (rank, r['label'])), 'wb')
            w.setnchannels(2)
            w.setsampwidth(2)
            w.setframerate(RATE)
            w.writeframes(pair.tobytes())
            w.close()
        print('the %d worst as a-then-b pairs in %s' % (min(args.top, len(good)), args.extract))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='cmd', required=True)
    c = sub.add_parser('compare', help='two recordings of a script, play by play')
    c.add_argument('slots', help="the host side's JSON (afx_soundtest writes it next to its WAV)")
    c.add_argument('a', help="the host side's WAV: the reference")
    c.add_argument('b', help='the recording to check, such as an HDMI capture of the console')
    c.add_argument('--b-channels', help='two channels of b, such as 0,1 of a four-channel capture')
    c.add_argument('--offset', type=float, help='seconds b starts after a, instead of finding it')
    c.add_argument('--start-search', type=float, default=120.0,
                   help='how late b may start, in seconds (default 120)')
    c.add_argument('--search', type=float, default=0.25,
                   help='how far each play may sit from where the previous one says, in seconds')
    c.add_argument('--tail', type=float, default=0.5, help='seconds after a play that belong to it')
    c.add_argument('--top', type=int, default=30, help='how many plays to list')
    c.add_argument('--json', help='every play as JSON')
    c.add_argument('--extract', help='write the worst plays as a-then-b WAV pairs to this folder')
    args = ap.parse_args()
    return compare(args)


if __name__ == '__main__':
    sys.exit(main())
