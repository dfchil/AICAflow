#!/usr/bin/env python3
"""Turn the AICAflow logo SVG into centre-line frames for anti-aliased PVR triangle strips.

Each stroke of the SVG (and each filled dot, as a stroke of length zero) becomes a run of
frames: a point on the stroke's centre line and a normal. At run time the program offsets
every frame along its normal to make three strips per stroke: an opaque core and a
one-pixel alpha feather on each side. Doing the offsets at run time keeps the feather one
pixel wide at any zoom. Round caps and sharp round joins come from turning the
cross-section around the point inside the same strips. Colours are the dark-mode palette
with each stroke's opacity as alpha, gradients evaluated per frame; the program blends them
over its background at run time. No textures.

Handles only what the AICAflow logo files use: groups with stroke and fill, classes from
the file's palette, translate/scale/rotate transforms, paths with M L H V Q A Z and h v,
rect with rx, circle and linearGradient strokes with opacity.
"""
import math, re, sys
import xml.etree.ElementTree as ET

NS = "{http://www.w3.org/2000/svg}"

def hexrgb(s):
    s = s.lstrip("#"); return tuple(int(s[i:i+2], 16) for i in (0, 2, 4))

def exact565(hexstr):
    """The nearest colour RGB565 holds exactly (red and blue in steps of 8, green
    in steps of 4), so a flat area of it shows no dither in 16-bit modes."""
    rgb = hexrgb(hexstr)
    q = [min(255, round(c/step)*step) for c, step in zip(rgb, (8, 4, 8))]
    return "#" + "".join(f"{c:02x}" for c in q)

def with_alpha(rgb, a):
    return (round(a*255),) + tuple(round(c) for c in rgb)

# ---- transforms (2x3 affine) ----
def mul(a, b):
    return (a[0]*b[0] + a[2]*b[1], a[1]*b[0] + a[3]*b[1], a[0]*b[2] + a[2]*b[3], a[1]*b[2] + a[3]*b[3],
            a[0]*b[4] + a[2]*b[5] + a[4], a[1]*b[4] + a[3]*b[5] + a[5])
IDENT = (1, 0, 0, 1, 0, 0)
def parse_transform(s):
    m = IDENT
    for name, args in re.findall(r"(\w+)\(([^)]*)\)", s or ""):
        v = [float(x) for x in re.split(r"[ ,]+", args.strip()) if x]
        if name == "translate":
            t = (1, 0, 0, 1, v[0], v[1] if len(v) > 1 else 0)
        elif name == "scale":
            t = (v[0], 0, 0, v[1] if len(v) > 1 else v[0], 0, 0)
        elif name == "rotate":
            r = math.radians(v[0]); c, s_ = math.cos(r), math.sin(r)
            t = (c, s_, -s_, c, 0, 0)
            if len(v) == 3:
                t = mul(mul((1, 0, 0, 1, v[1], v[2]), t), (1, 0, 0, 1, -v[1], -v[2]))
        else:
            raise ValueError(f"transform {name}")
        m = mul(m, t)
    return m
def apply(m, p): return (m[0]*p[0] + m[2]*p[1] + m[4], m[1]*p[0] + m[3]*p[1] + m[5])
def scale_of(m): return math.sqrt(abs(m[0]*m[3] - m[1]*m[2]))

# ---- path flattening ----
def arc_points(p0, rx, ry, phi, large, sweep, p1, seg_len=0.25):
    # SVG endpoint arc to centre form (SVG 1.1 implementation notes, F.6.5)
    if rx == 0 or ry == 0: return [p1]
    phi = math.radians(phi); cp, sp = math.cos(phi), math.sin(phi)
    dx, dy = (p0[0] - p1[0])/2, (p0[1] - p1[1])/2
    x1, y1 = cp*dx + sp*dy, -sp*dx + cp*dy
    rx, ry = abs(rx), abs(ry)
    lam = x1*x1/(rx*rx) + y1*y1/(ry*ry)
    if lam > 1: rx *= math.sqrt(lam); ry *= math.sqrt(lam)
    num = rx*rx*ry*ry - rx*rx*y1*y1 - ry*ry*x1*x1
    den = rx*rx*y1*y1 + ry*ry*x1*x1
    co = math.sqrt(max(0, num/den)) * (-1 if large == sweep else 1)
    cxp, cyp = co*rx*y1/ry, -co*ry*x1/rx
    cx = cp*cxp - sp*cyp + (p0[0] + p1[0])/2
    cy = sp*cxp + cp*cyp + (p0[1] + p1[1])/2
    ang = lambda ux, uy, vx, vy: math.atan2(ux*vy - uy*vx, ux*vx + uy*vy)
    t1 = ang(1, 0, (x1 - cxp)/rx, (y1 - cyp)/ry)
    dt = ang((x1 - cxp)/rx, (y1 - cyp)/ry, (-x1 - cxp)/rx, (-y1 - cyp)/ry)
    if not sweep and dt > 0: dt -= 2*math.pi
    elif sweep and dt < 0: dt += 2*math.pi
    n = max(4, int(abs(dt)*max(rx, ry)/seg_len))
    pts = []
    for i in range(1, n + 1):
        t = t1 + dt*i/n
        x, y = rx*math.cos(t), ry*math.sin(t)
        pts.append((cp*x - sp*y + cx, sp*x + cp*y + cy))
    return pts

def flatten_path(d):
    toks = re.findall(r"[MLHVQAZmlhvqaz]|-?[\d.]+(?:e-?\d+)?", d)
    i = 0; cmd = None; cur = (0.0, 0.0); start = cur; subs = []; sub = None; closed = []
    def num():
        nonlocal i; v = float(toks[i]); i += 1; return v
    while i < len(toks):
        if re.match(r"[A-Za-z]", toks[i]): cmd = toks[i]; i += 1
        if cmd in "Mm":
            p = (num(), num()); cur = p if cmd == "M" else (cur[0] + p[0], cur[1] + p[1]); start = cur
            sub = [cur]; subs.append(sub); closed.append(False); cmd = "L" if cmd == "M" else "l"
        elif cmd == "L": cur = (num(), num()); sub.append(cur)
        elif cmd == "l": p = (num(), num()); cur = (cur[0] + p[0], cur[1] + p[1]); sub.append(cur)
        elif cmd == "H": cur = (num(), cur[1]); sub.append(cur)
        elif cmd == "h": cur = (cur[0] + num(), cur[1]); sub.append(cur)
        elif cmd == "V": cur = (cur[0], num()); sub.append(cur)
        elif cmd == "v": cur = (cur[0], cur[1] + num()); sub.append(cur)
        elif cmd == "Q":
            c = (num(), num()); e = (num(), num()); p0 = cur
            for k in range(1, 33):
                t = k/32; sub.append(((1-t)**2*p0[0] + 2*(1-t)*t*c[0] + t*t*e[0], (1-t)**2*p0[1] + 2*(1-t)*t*c[1] + t*t*e[1]))
            cur = e
        elif cmd == "A":
            rx, ry, phi, la, sw, x, y = num(), num(), num(), num(), num(), num(), num()
            sub.extend(arc_points(cur, rx, ry, phi, int(la), int(sw), (x, y))); cur = (x, y)
        elif cmd in "Zz":
            closed[-1] = True; cur = start; cmd = None
        else:
            raise ValueError(f"path command {cmd}")
    return list(zip(subs, closed))

def rrect_outline(x, y, w, h, rx):
    if not rx: return [(x, y), (x + w, y), (x + w, y + h), (x, y + h)]
    pts = []
    for cx, cy, a0 in ((x + w - rx, y + rx, -90), (x + w - rx, y + h - rx, 0), (x + rx, y + h - rx, 90), (x + rx, y + rx, 180)):
        for k in range(0, 33):
            a = math.radians(a0 + 90*k/32); pts.append((cx + rx*math.cos(a), cy + rx*math.sin(a)))
    return pts

# ---- strokes to centre-line frames ----
# Lengths in logo units unless named _px. PX is the most pixels per logo unit the program will
# draw at; flattening and turning steps are made fine enough for that zoom.
TOL_PX = 0.08        # largest gap between a curve and its flattened version
TURN_TOL_PX = 0.2    # the same for round caps and joins
SMOOTH_TURN = 25.0   # bends up to this many degrees get one mitred frame

def dist_to_seg(p, a, b):
    dx, dy = b[0] - a[0], b[1] - a[1]; L2 = dx*dx + dy*dy
    if L2 == 0: return math.dist(p, a)
    t = max(0, min(1, ((p[0] - a[0])*dx + (p[1] - a[1])*dy)/L2))
    return math.dist(p, (a[0] + t*dx, a[1] + t*dy))

def simplify(pts, tol):
    """Douglas-Peucker on an open polyline."""
    if len(pts) < 3: return pts
    keep = [False]*len(pts); keep[0] = keep[-1] = True; stack = [(0, len(pts) - 1)]
    while stack:
        i, j = stack.pop(); best, k = -1, None
        for m in range(i + 1, j):
            d = dist_to_seg(pts[m], pts[i], pts[j])
            if d > best: best, k = d, m
        if k is not None and best > tol:
            keep[k] = True; stack += [(i, k), (k, j)]
    return [p for p, f in zip(pts, keep) if f]

def frames_for(pts, closed, r, px):
    """Frames (point, normal scaled by the mitre factor, side) along a round-capped, round-joined stroke.

    The program offsets each frame along its normal to make the strip rows. side is 0 for frames both
    edge feathers need, or +1/-1 for frames inside a cap or a sharp join that only the outer feather
    needs: on the inner side the turning cross-section stays inside the stroke."""
    R = r + 0.5/px                       # outer edge of the feather at the largest zoom
    R_px = R*px
    def steps(sweep):
        if R_px <= TURN_TOL_PX: return 1
        return max(1, math.ceil(abs(sweep)/(2*math.acos(1 - TURN_TOL_PX/R_px))))
    p = [pts[0]]
    for q in pts[1:]:
        if math.dist(q, p[-1]) > 1e-4: p.append(q)
    if closed and len(p) > 2 and math.dist(p[0], p[-1]) < 1e-4: p.pop()
    if len(p) == 1:   # a dot: turn the diameter through half a turn
        n = steps(math.pi)
        return [(p[0], (math.cos(math.pi*k/n), math.sin(math.pi*k/n)), 0) for k in range(n + 1)]
    segs = list(zip(p, p[1:] + ([p[0]] if closed else [])))
    norms = []
    for a, b in segs:
        dx, dy = b[0] - a[0], b[1] - a[1]; L = math.hypot(dx, dy); norms.append((-dy/L, dx/L))
    ang = lambda n: math.atan2(n[1], n[0])
    def turn(c, a0, a1, near):
        n = steps(a1 - a0); am = (a0 + a1)/2
        q = (c[0] + R*math.cos(am), c[1] + R*math.sin(am))
        side = -1 if any(dist_to_seg(q, a, b) < R*0.999 for a, b in near) else 1
        return [(c, (math.cos(a0 + (a1 - a0)*k/n), math.sin(a0 + (a1 - a0)*k/n)), 0 if k in (0, n) else side)
                for k in range(n + 1)]
    def join(k, n0, n1):
        t = math.atan2(n0[0]*n1[1] - n0[1]*n1[0], n0[0]*n1[0] + n0[1]*n1[1])
        if abs(math.degrees(t)) <= SMOOTH_TURN:
            mx, my = n0[0] + n1[0], n0[1] + n1[1]; L = math.hypot(mx, my); s = 1/math.cos(t/2)
            return [(p[k], (mx/L*s, my/L*s), 0)]
        a0 = ang(n0); return turn(p[k], a0, a0 + t, (segs[k - 1], segs[k % len(segs)]))
    fr = []
    if closed:
        for k in range(len(p)): fr += join(k, norms[k - 1], norms[k])
        fr.append(fr[0])
    else:
        a0 = ang(norms[0]); fr += turn(p[0], a0 - math.pi, a0, segs[:1])
        for k in range(1, len(p) - 1): fr += join(k, norms[k - 1], norms[k])
        a1 = ang(norms[-1]); fr += turn(p[-1], a1, a1 + math.pi, segs[-1:])
    return fr

def build(svg_path, palette, px):
    root = ET.parse(svg_path).getroot()
    grads = {}
    for g in root.iter(NS + "linearGradient"):
        stops = [(float(s.get("offset")), hexrgb(s.get("stop-color"))) for s in g.findall(NS + "stop")]
        grads[g.get("id")] = (float(g.get("x1")), float(g.get("x2")), stops)
    strokes = []   # (half-width, paint depth, [(point, normal, side, argb)])
    depth = 0

    def colour_fn(spec, op, m):
        if not spec.startswith("url(#"):
            c = with_alpha(hexrgb(spec), op); return lambda x: c
        x1, x2, stops = grads[spec[5:-1]]
        sx1, sx2 = apply(m, (x1, 0))[0], apply(m, (x2, 0))[0]
        def at(x):
            t = min(1, max(0, (x - sx1)/(sx2 - sx1)))
            for (o0, c0), (o1, c1) in zip(stops, stops[1:]):
                if t <= o1:
                    u = 0 if o1 == o0 else (t - o0)/(o1 - o0)
                    return with_alpha(tuple(a + (b - a)*u for a, b in zip(c0, c1)), op)
            return with_alpha(stops[-1][1], op)
        return at

    def polylines(pts_list, m):
        tol = TOL_PX/px; out = []
        for pts, closed in pts_list:
            sp = [apply(m, q) for q in pts]
            if not closed and len(sp) > 2 and math.dist(sp[0], sp[-1]) < 0.05/px: closed = True
            if closed:   # simplify the two halves so the seam stays a vertex
                h = len(sp)//2; sp = simplify(sp[:h + 1], tol)[:-1] + simplify(sp[h:] + [sp[0]], tol)[:-1]
            else:
                sp = simplify(sp, tol)
            out.append((sp, closed))
        return out

    def add(pts, closed, r, col):
        fr = frames_for(pts, closed, r, px)
        strokes.append((r, depth, [(c, n, side, col(c[0])) for c, n, side in fr]))

    def walk(el, st, m):
        nonlocal depth
        st = dict(st)
        cls = el.get("class")
        if cls and cls in palette: st[palette[cls][0]] = palette[cls][1]
        for a in ("stroke", "fill", "stroke-width", "stroke-opacity", "fill-opacity"):
            if el.get(a) is not None: st[a] = el.get(a)
        m = mul(m, parse_transform(el.get("transform")))
        tag = el.tag.replace(NS, "")
        if tag in ("defs", "style", "title", "linearGradient", "mask", "clipPath"): return
        r = float(st.get("stroke-width", 1))*scale_of(m)/2
        stroked = st.get("stroke", "none") != "none"
        painted = True
        if tag == "path" and stroked:
            col = colour_fn(st["stroke"], float(st.get("stroke-opacity", 1)), m)
            for sp, closed in polylines(flatten_path(el.get("d")), m): add(sp, closed, r, col)
        elif tag == "rect" and stroked:
            x, y, w, h = (float(el.get(a, 0)) for a in ("x", "y", "width", "height"))
            col = colour_fn(st["stroke"], float(st.get("stroke-opacity", 1)), m)
            for sp, closed in polylines([(rrect_outline(x, y, w, h, float(el.get("rx", 0))), True)], m):
                add(sp, closed, r, col)
        elif tag == "circle":   # a filled dot is a stroke of length zero
            col = colour_fn(st["fill"], float(st.get("fill-opacity", 1)), m)
            add([apply(m, (float(el.get("cx")), float(el.get("cy"))))], False, float(el.get("r"))*scale_of(m), col)
        elif tag in ("g", "svg"):
            painted = False
        else:
            raise ValueError(f"unsupported element {tag}")
        if painted: depth += 1
        for ch in el: walk(ch, st, m)

    walk(root, {"fill": "#000000"}, IDENT)
    return strokes, [float(v) for v in root.get("viewBox").split()]

def mark_strokes(strokes, right):
    """How many strokes, from the first, lie wholly left of x = right; all that do must come before
    the rest. Also their box (x, y, w, h), stroke widths included. For the mark, and for the
    strokes before the name's last word."""
    left_of = [all(c[0] + r < right for c, n, side, col in fr) for r, depth, fr in strokes]
    count = left_of.index(False) if False in left_of else len(left_of)
    if count == 0 or any(left_of[count:]):
        raise ValueError(f"the strokes left of x = {right} do not all come first")
    x0 = min(c[0] - r for r, d, fr in strokes[:count] for c, *_ in fr)
    y0 = min(c[1] - r for r, d, fr in strokes[:count] for c, *_ in fr)
    x1 = max(c[0] + r for r, d, fr in strokes[:count] for c, *_ in fr)
    y1 = max(c[1] + r for r, d, fr in strokes[:count] for c, *_ in fr)
    return count, (x0, y0, x1 - x0, y1 - y0)

def emit(strokes, vb, name, px, mark_px, mark, word_first):
    N = name.upper(); frames = []
    lines = []
    stroke_lines = []
    for r, depth, fr in strokes:
        # The program ends each strip at the stroke's last frame, so both ends must be shared frames.
        assert fr[0][2] == 0 and fr[-1][2] == 0
        assert len(frames) + len(fr) <= 0xffff
        stroke_lines.append(f"  {{{len(frames)}, {len(fr)}, {depth}, {r:.4f}f}},")
        frames += fr
    lines += [f"/* Generated from the logo SVG by tools/svg2strips.py: do not edit.",
              f" * {len(strokes)} strokes, {len(frames)} frames, made for up to {px:.3f} pixels per logo unit;",
              f" * the mark, the first {mark[0]} strokes, for up to {mark_px:.3f}. */",
              f"#define {N}_VIEW_X {vb[0]:.1f}f", f"#define {N}_VIEW_Y {vb[1]:.1f}f",
              f"#define {N}_VIEW_W {vb[2]:.1f}f", f"#define {N}_VIEW_H {vb[3]:.1f}f",
              f"#define {N}_MAX_PX_PER_UNIT {px:.4f}f",
              f"#define {N}_MARK_MAX_PX_PER_UNIT {mark_px:.4f}f",
              f"/* The mark, the chip, is the first {N}_MARK_STROKES strokes; the rest are the name. */",
              f"#define {N}_MARK_STROKES {mark[0]}",
              f"#define {N}_MARK_X {mark[1][0]:.1f}f", f"#define {N}_MARK_Y {mark[1][1]:.1f}f",
              f"#define {N}_MARK_W {mark[1][2]:.1f}f", f"#define {N}_MARK_H {mark[1][3]:.1f}f",
              f"/* The last word of the name, \"flow\", starts at stroke {N}_WORD_FIRST. */",
              f"#define {N}_WORD_FIRST {word_first}",
              f"static const logo_frame_t {name}_frames[{len(frames)}] = {{"]
    for c, n, side, argb in frames:
        lines.append(f"  {{{c[0]:.3f}f, {c[1]:.3f}f, {n[0]:.4f}f, {n[1]:.4f}f, "
                     f"0x{(argb[0] << 24) | (argb[1] << 16) | (argb[2] << 8) | argb[3]:08x}u, {side}}},")
    lines.append("};")
    lines.append(f"static const logo_stroke_t {name}_strokes[{len(strokes)}] = {{")
    lines += stroke_lines
    lines.append("};")
    return "\n".join(lines) + "\n", len(frames)

if __name__ == "__main__":
    import argparse
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("svg"); ap.add_argument("out"); ap.add_argument("name")
    ap.add_argument("--max-px-per-unit", type=float, required=True,
                    help="largest zoom the program draws the whole logo at, in screen pixels per logo unit")
    ap.add_argument("--mark-right", type=float, required=True,
                    help="the strokes wholly left of this x are the mark; they must come first")
    ap.add_argument("--mark-max-px-per-unit", type=float, required=True,
                    help="largest zoom the program draws the mark at, alone")
    ap.add_argument("--word-left", type=float, required=True,
                    help="the strokes wholly left of this x are the mark and the name's first word; they must come first")
    a = ap.parse_args()
    # The dark-mode palette, made for a dark background, rounded to colours
    # RGB565 holds exactly: the solid strokes show no dither in 16-bit modes.
    ink, word = exact565("#eef1f8"), exact565("#ff8a4c")
    palette = {"ink": ("stroke", ink), "ink-fill": ("fill", ink), "word": ("stroke", word)}
    # The mark is flattened for its own closest zoom, the rest for the whole logo's.
    strokes, vb = build(a.svg, palette, a.max_px_per_unit)
    close, _ = build(a.svg, palette, a.mark_max_px_per_unit)
    count, box = mark_strokes(strokes, a.mark_right)
    assert mark_strokes(close, a.mark_right)[0] == count
    strokes = close[:count] + strokes[count:]
    word_first, _ = mark_strokes(strokes, a.word_left)
    assert count < word_first < len(strokes)
    text, nf = emit(strokes, vb, a.name, a.max_px_per_unit, a.mark_max_px_per_unit, (count, box), word_first)
    open(a.out, "w").write(text)
    print(f"{a.name}: {len(strokes)} strokes, {nf} frames")
