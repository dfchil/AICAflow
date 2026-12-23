#!/usr/bin/env python3
"""Split one song's sample bank into two banks that take turns in AICA RAM.

Bank A holds the samples whose voices are all silent by the swap time S, bank B
the samples first played at S + GAP or later, and the core bank everything
else.  At S the player unbinds A, frees it and loads B in its place, so the
song needs only core + max(A, B) bytes of AICA RAM at once.

    bank_swap.py fades TIMELINE NAMES.afi INVENTORY.json PROFILE.afp S GAP OUT.afp
    bank_swap.py split TIMELINE NAMES.afi S GAP OUT.json
    bank_swap.py banks FULL.afb NAMES.afi SPLIT.json OUTDIR

TIMELINE is afx_timeline's output for the profiled flow.  `fades` adds AFP
overrides that shorten the release of notes keyed off before S whose tail
would otherwise ring past S, when that is all that keeps their sample out of
bank A.  `split` with S = auto searches 50 ms steps for the S that saves the
most RAM.  `banks` cuts A.afb and B.afb out of the full bank.
"""
import json, os, struct, sys

# AICA decay times in ms for an envelope rate 0..63 (attack-free rates).
DR = [100000, 100000, 118200.0, 101300.0, 88600.0, 70900.0, 59100.0, 50700.0, 44300.0, 35500.0,
      29600.0, 25300.0, 22200.0, 17700.0, 14800.0, 12700.0, 11100.0, 8900.0, 7400.0, 6300.0,
      5500.0, 4400.0, 3700.0, 3200.0, 2800.0, 2200.0, 1800.0, 1600.0, 1400.0, 1100.0,
      920.0, 790.0, 690.0, 550.0, 460.0, 390.0, 340.0, 270.0, 230.0, 200.0,
      170.0, 140.0, 110.0, 98.0, 85.0, 68.0, 57.0, 49.0, 43.0, 34.0,
      28.0, 25.0, 22.0, 18.0, 14.0, 12.0, 11.0, 8.5, 7.1, 6.1, 5.4, 4.3, 3.6, 3.1]


def release_s(env_dr):
    """Release time of an ENV_DR word: RR in bits 0-4, KRS in bits 10-13."""
    rr, krs = env_dr & 31, (env_dr >> 10) & 15
    if not rr:
        return 1e9
    # With KRS != 15 the pitch term is left out: an upper bound.
    rate = 2 * rr if krs == 15 else min(63, 2 * rr + 2 * krs)
    return DR[rate] / 1000.0


def samples(afi):
    d = open(afi, 'rb').read()
    out = []
    for i in range(struct.unpack_from('<I', d, 20)[0]):
        off, rate, frames, fmt = struct.unpack_from('<4I', d, 32 + 32 * i)
        name = d[48 + 32 * i:64 + 32 * i].split(b'\0')[0].decode(errors='replace')
        size = (frames + 1) // 2 if fmt == 2 else frames if fmt == 1 else 2 * frames
        out.append(dict(i=i, rel=off - 32, size=size, bytes=(size + 31) & ~31, name=name))
    return out


def timeline(path):
    """Notes with the time their voice falls silent, and key-offs per channel."""
    notes, offs, end = [], {}, 0
    for line in open(path):
        f = line.split()
        if f[0] == 'N':
            notes.append(dict(t=float(f[1]), ch=int(f[2]), addr=int(f[4]), dr=int(f[5])))
        elif f[0] == 'K':
            offs.setdefault(int(f[2]), []).append(float(f[1]))
        elif f[0] == 'E':
            end = float(f[1])
    by_ch = {}
    for n in notes:
        by_ch.setdefault(n['ch'], []).append(n['t'])
    for n in notes:
        later = [t for t in by_ch[n['ch']] if t > n['t']]
        keyoffs = [t for t in offs.get(n['ch'], []) if t >= n['t']]
        cut = later[0] if later else 1e9
        n['ko'] = keyoffs[0] if keyoffs else 1e9
        n['end'] = cut if cut <= n['ko'] else n['ko'] + release_s(n['dr'])
        if n['end'] > 1e8:
            n['end'] = end + 60
    return notes, end


def attach(notes, smp):
    for n in notes:
        n['s'] = max((x for x in smp if x['rel'] <= n['addr']), key=lambda x: x['rel'])['i']


def spans(notes, smp):
    for s in smp:
        s['first'], s['last'] = 1e9, -1
    for n in notes:
        s = smp[n['s']]
        s['first'] = min(s['first'], n['t'])
        s['last'] = max(s['last'], n['end'])


def choose(smp, S, gap):
    A = [s for s in smp if s['last'] <= S]
    B = [s for s in smp if s['first'] >= S + gap]
    return A, B, sum(s['bytes'] for s in A), sum(s['bytes'] for s in B)


def fades(tl, afi, inventory, profile, S, gap, out):
    smp = samples(afi)
    notes, _ = timeline(tl)
    attach(notes, smp)
    fix = []
    for s in smp:
        used = [n for n in notes if n['s'] == s['i']]
        if not used or min(n['t'] for n in used) >= S:
            continue
        late = [n for n in used if n['end'] > S]
        if not late or any(n['ko'] > S - 0.04 for n in late):
            continue  # nothing rings past S, or a note is still held there
        plan = []
        for n in late:
            room = S - 0.01 - n['ko']
            rr = next((r for r in range(1, 32) if release_s((n['dr'] & ~31) | r) <= room), None)
            if rr is None:
                plan = None
                break
            plan.append((n, (n['dr'] & ~31) | rr))
        for n, dr in plan or ():
            n['end'] = n['ko'] + release_s(dr)
            fix.append((n, dr, s['name']))
    spans(notes, smp)
    _, _, a, b = choose(smp, S, gap)
    total = sum(s['bytes'] for s in smp)
    print(f"S {S:.2f}: {len(fix)} releases shortened ({len(set(x[2] for x in fix))} samples); "
          f"A {a} B {b}; peak {total - min(a, b)} B")
    inv = json.load(open(inventory))
    p = json.load(open(profile))
    for n, dr, _ in fix:
        tick = round(n['t'] * 1000)
        ev = [e['event'] for e in inv if e['event']['tick'] == tick and e['event']['channel'] == n['ch']]
        if len(ev) != 1:
            sys.exit(f'no single event at tick {tick} channel {n["ch"]}: {ev}')
        p['overrides'].append({'event': ev[0], 'parameters': {'env_dr': dr}})
    json.dump(p, open(out, 'w'), indent=1)


def split(tl, afi, S, gap, out):
    smp = samples(afi)
    notes, end = timeline(tl)
    attach(notes, smp)
    spans(notes, smp)
    total = sum(s['bytes'] for s in smp)
    best = None
    for k in (range(int(end * 20)) if S == 'auto' else [round(float(S) * 20)]):
        A, B, a, b = choose(smp, k / 20, gap)
        if best is None or min(a, b) > best[0]:
            best = (min(a, b), k / 20, a, b, A, B)
    saved, S, a, b, A, B = best
    if not A or not B:
        sys.exit(f'no swap at {S:.2f} s: A {len(A)} samples, B {len(B)}')
    print(f"total {total} B; swap at {S:.2f} s, B plays from {S + gap:.2f} s: A {a} B, B {b} B; "
          f"peak {total - saved} B; last A voice ends {max(s['last'] for s in A):.2f} s, "
          f"first B note {min(s['first'] for s in B):.2f} s")
    unused = [s['name'] for s in smp if s['first'] > 1e8]
    if unused:
        print('never played:', unused)
    json.dump(dict(swap=S, gap=gap, A=[s['i'] for s in A], B=[s['i'] for s in B]), open(out, 'w'))


def fnv(data, seed):
    x = seed
    for b in data:
        x = ((x ^ b) * 16777619) & 0xffffffff
    return x or 1


def banks(full, afi, plan, outdir):
    """A.afb and B.afb: the full bank's header with these samples, 32-byte aligned."""
    sp = json.load(open(plan))
    d = open(full, 'rb').read()
    payload, smp = d[32:], samples(afi)
    for name in ('A', 'B'):
        body = bytearray()
        for i in sp[name]:
            s = smp[i]
            body += b'\0' * (-len(body) % 32)
            body += payload[s['rel']:s['rel'] + s['size']]
        body += b'\0' * (-len(body) % 32)
        body = bytes(body)
        head = bytearray(d[:32])
        struct.pack_into('<IIIII', head, 8, fnv(body, 2166136261), fnv(body, 2166136261 ^ 0x9e3779b9),
                         32, len(body), 32 + len(body))
        open(os.path.join(outdir, name + '.afb'), 'wb').write(bytes(head) + body)
        print(name, len(sp[name]), 'samples', len(body), 'bytes')


def main(argv):
    if len(argv) < 2:
        sys.exit(__doc__)
    cmd, a = argv[1], argv[2:]
    if cmd == 'fades' and len(a) == 7:
        fades(a[0], a[1], a[2], a[3], float(a[4]), float(a[5]), a[6])
    elif cmd == 'split' and len(a) == 5:
        split(a[0], a[1], a[2], float(a[3]), a[4])
    elif cmd == 'banks' and len(a) == 4:
        banks(*a)
    else:
        sys.exit(__doc__)


main(sys.argv)
