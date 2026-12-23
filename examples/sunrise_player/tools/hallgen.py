"""Generates hall.h: a concert-hall reverb for the AICA DSP (AICAflow API).

MIXS0 -> 25 ms pre-delay -> 3 series allpasses -> 6 parallel damped combs,
each with its own feedback so all decay at the same RT60 -> one allpass per
side on decorrelated comb sums -> plus 2 early reflections per side, taken
from the pre-delay line -> EFREG left/right.

Hardware rules followed (aicaflow/dsp.h): 128 steps per sample; MRD/MWT only
on odd steps; a read issued by MRD at step k is latched by IWT at k+2 and is
usable from k+3; TWT/EWT/MWT write the previous step's ACC; TEMP rotates by
one index per sample (a value written to TEMP[t] is TEMP[t+1] next sample).
Each odd step carries at most one of MRD, IWT, MWT (the validated pattern).

usage: python3 tools/hallgen.py [RT60_s] [damping] [wet] > code/hall.h

The defaults are the sunrise example's hall.
"""
import math, os, sys

RT60 = float(sys.argv[1]) if len(sys.argv) > 1 else 3.3
DAMP = float(sys.argv[2]) if len(sys.argv) > 2 else 0.75
WET = float(sys.argv[3]) if len(sys.argv) > 3 else 1.0
FS = 44100

PREDELAY = 1100                                  # 25 ms
ER = {0: [(1543, 0.32), (2659, -0.24)],          # left: 35 ms, 60 ms
      1: [(1877, -0.30), (3221, 0.22)]}          # right: 43 ms, 73 ms
IN_AP = [(223, 0.70), (557, 0.65), (409, 0.60)]
COMBS = [2311, 2687, 2953, 3251, 3539, 3907]     # 52..89 ms, no common factors
OUT_AP = {0: (347, 0.6), 1: (461, 0.6)}
IN_GAIN = float(os.environ.get("IN_GAIN", "0.5"))
COMB_IN = 0.3
BANDWIDTH = float(os.environ.get("BANDWIDTH", "0.7"))   # input one-pole pole
SIGNS = {0: [1, -1, 1, -1, 1, -1], 1: [1, 1, -1, -1, 1, -1]}
COMB_OUT = float(os.environ.get("COMB_OUT", "0.35"))

STEPS = 128
steps = [dict() for _ in range(STEPS)]
coef = [0] * STEPS
madrs = [0] * 64
mem = {}            # odd step -> "MRD"/"IWT"/"MWT"
ready = {}          # MEMS index -> first step it may be read
cursor = 0
pending = None
log = []


def q(x):
    v = int(round(x * 32768 / 8)) * 8
    return max(-32768, min(32760, v))


def arith(value=0.0, **fields):
    global cursor, pending
    assert cursor < STEPS, "program does not fit in 128 steps"
    s = steps[cursor]
    s.update(fields)
    if pending:
        s.update(pending)
        pending = None
    coef[cursor] = q(value)
    cursor += 1
    return cursor - 1


def idle():
    arith(0.0, zero=1)


def wait_for(m):
    while cursor < ready[m]:
        idle()


def op_in(g):
    return arith(g, xsel=1, ira=32, zero=1)


def op_mems(m, g, acc=False):
    if not acc:
        wait_for(m)
    assert cursor >= ready[m], "MEMS %d not ready inside a chain" % m
    return arith(g, xsel=1, ira=m, **({"bsel": 1} if acc else {"zero": 1}))


def op_temp(t, g, acc=False):
    return arith(g, tra=t, **({"bsel": 1} if acc else {"zero": 1}))


def store(t):
    global pending
    assert pending is None
    pending = {"twt": 1, "twa": t}


def emit(ch):
    global pending
    assert pending is None
    pending = {"ewt": 1, "ewa": ch}


# ---- delay memory layout: each line [base, base + longest tap]
lines, next_base = {}, 0


def line(name, length):
    global next_base
    lines[name] = next_base
    next_base += length + 2
    assert next_base < 65536


masa_next = 0


def addr(value):
    global masa_next
    madrs[masa_next] = value
    masa_next += 1
    return masa_next - 1


line("pre", max(PREDELAY, max(d for side in ER.values() for d, _ in side)))
for i, (n, _) in enumerate(IN_AP):
    line("ap%d" % i, n)
for i, n in enumerate(COMBS):
    line("comb%d" % i, n)
for ch, (n, _) in OUT_AP.items():
    line("oap%d" % ch, n)

# ---- reads, issued up front in the order they are needed: MRD k, IWT k+2
mems_next = 0
read_step = 1


def read(offset):
    global mems_next, read_step
    k = read_step
    while k in mem or (k + 2) in mem:
        k += 2
    m = mems_next
    mems_next += 1
    a = addr(offset)
    steps[k].update(mrd=1, masa=a)
    steps[k + 2].update(iwt=1, iwa=m)
    mem[k], mem[k + 2] = "MRD", "IWT"
    ready[m] = k + 3
    read_step = k + 4
    return m


r_pre = read(lines["pre"] + PREDELAY)
r_ap = [read(lines["ap%d" % i] + n) for i, (n, _) in enumerate(IN_AP)]
r_comb = [read(lines["comb%d" % i] + n) for i, n in enumerate(COMBS)]
r_oap = {ch: read(lines["oap%d" % ch] + n) for ch, (n, _) in OUT_AP.items()}
r_er = {ch: [(read(lines["pre"] + d), g) for d, g in taps] for ch, taps in ER.items()}

# ---- TEMP plan: scratch 2..60, comb state at 100 + 4i (read back at +1)
T_IN, T_X = 2, 4
T_APY = [6, 8, 10]
T_APW = [12, 14, 16]
T_COMBW = [20, 22, 24, 26, 28, 30]
T_SUM = {0: 34, 1: 36}
T_OY = {0: 38, 1: 40}
T_OW = {0: 42, 1: 44}
T_STATE = [100 + 4 * i for i in range(len(COMBS))]
writes = []          # (MADRS write index, TEMP holding the value)

# input, scaled for headroom, goes into the pre-delay line
op_in(IN_GAIN * (1.0 - BANDWIDTH))
op_temp(T_IN + 1, BANDWIDTH, acc=True)          # last sample's T_IN = filter state
store(T_IN)
writes.append((addr(lines["pre"]), T_IN))

# pre-delay output
op_mems(r_pre, 1.0)
store(T_X)
x = T_X
# input diffusion: y = d - g*x ; w = x + g*y
for i, (n, g) in enumerate(IN_AP):
    op_mems(r_ap[i], 1.0)
    op_temp(x, -g, acc=True)
    store(T_APY[i])
    op_temp(x, 1.0)
    op_temp(T_APY[i], g, acc=True)
    store(T_APW[i])
    writes.append((addr(lines["ap%d" % i]), T_APW[i]))
    x = T_APY[i]
# combs: y = (1-d)*delay + d*y[n-1] ; w = cin*x + fb*y, fb sets RT60 per length
fbs = []
for i, n in enumerate(COMBS):
    fb = 10 ** (-3.0 * n / FS / RT60)
    fbs.append(fb)
    op_mems(r_comb[i], 1.0 - DAMP)
    op_temp(T_STATE[i] + 1, DAMP, acc=True)
    store(T_STATE[i])
    op_temp(x, COMB_IN)
    op_temp(T_STATE[i], fb, acc=True)
    store(T_COMBW[i])
    writes.append((addr(lines["comb%d" % i]), T_COMBW[i]))
# per side: signed comb sum -> output allpass -> plus early reflections -> EFREG
for ch in (0, 1):
    for i in range(len(COMBS)):
        op_temp(T_STATE[i], SIGNS[ch][i] * COMB_OUT, acc=i > 0)
    store(T_SUM[ch])
    n, g = OUT_AP[ch]
    op_mems(r_oap[ch], 1.0)
    op_temp(T_SUM[ch], -g, acc=True)
    store(T_OY[ch])
    op_temp(T_SUM[ch], 1.0)
    op_temp(T_OY[ch], g, acc=True)
    store(T_OW[ch])
    writes.append((addr(lines["oap%d" % ch]), T_OW[ch]))
    op_temp(T_OY[ch], WET)
    for m, g in r_er[ch]:
        op_mems(m, g * WET, acc=True)
    emit(ch)
# delay writes: reload the value at an even step, MWT on the next (odd) one
for a, t in writes:
    if cursor % 2:
        idle()
    op_temp(t, 1.0)
    assert cursor not in mem, "write slot %d taken" % cursor
    mem[cursor] = "MWT"
    steps[cursor].update(mwt=1, masa=a)
    idle()
if pending:
    idle()
used = cursor
assert used <= STEPS, used

# every step multiplies by its own coefficient; untouched steps stay idle
for i, s in enumerate(steps):
    s.setdefault("ysel", 1)
    if not any(k in s for k in ("zero", "bsel", "xsel", "tra")):
        s["zero"] = 1

FIELDS = ["tra", "twt", "twa", "xsel", "ysel", "ira", "iwt", "iwa", "table", "mwt", "mrd",
          "ewt", "ewa", "adrl", "frcl", "shift", "yrl", "negb", "zero", "bsel", "nofl",
          "masa", "adreb", "nxadr"]
out = []
out.append("/* Generated by tools/hallgen.py: RT60 %.2f s, damping %.2f, wet %.2f, input %.2f, comb out %.2f, bandwidth %.2f.\n" % (RT60, DAMP, WET, IN_GAIN, COMB_OUT, BANDWIDTH))
out.append(" * %d of 128 steps, %d delay-memory words of 65536, %d MADRS.\n" % (used, next_base, masa_next))
out.append(" * Comb feedback: %s */\n" % ", ".join("%.3f" % f for f in fbs))
out.append("#include <aicaflow/dsp.h>\n\n")
out.append("static const afx_dsp_step_t sunrise_hall_steps[128] = {\n")
for i, s in enumerate(steps):
    body = ", ".join(".%s = %d" % (k, s[k]) for k in FIELDS if s.get(k))
    out.append("    [%d] = { %s },\n" % (i, body))
out.append("};\n")
out.append("static const int16_t sunrise_hall_coef[128] = { %s };\n" % ", ".join(str(c) for c in coef))
out.append("static const uint16_t sunrise_hall_madrs[64] = { %s };\n\n" % ", ".join(str(m) for m in madrs))
out.append("""static int sunrise_hall_program(afx_dsp_program_t *program) {
    int result = afx_dsp_program_init(program);
    for (unsigned i = 0; !result && i < 128; ++i)
        result = afx_dsp_program_step(program, (uint8_t)i, &sunrise_hall_steps[i]);
    for (unsigned i = 0; !result && i < 128; ++i)
        result = afx_dsp_program_coefficient(program, (uint8_t)i, sunrise_hall_coef[i]);
    for (unsigned i = 0; !result && i < 64; ++i)
        result = afx_dsp_program_address(program, (uint8_t)i, sunrise_hall_madrs[i]);
    return result;
}
""")
sys.stdout.write("".join(out))
sys.stderr.write("steps used %d, memory words %d, MADRS %d, reads end at step %d\n"
                 % (used, next_base, masa_next, read_step))
