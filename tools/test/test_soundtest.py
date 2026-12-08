"""soundtest.py compare on made-up recordings: a host WAV of decaying tones, a steady one and a
short tone played twice 200 ms apart, and a "console" one that starts later, at 48 kHz, 2 dB
louder, with one tone a semitone sharp. Each play must be found where it is, to the sample's
millisecond: not at a later, decayed part (louder b), not cycles early (a steady tone) and not at
the other play of the same sound."""
from pathlib import Path
import json
import subprocess
import sys
import wave
from tempfile import TemporaryDirectory

try:
    import numpy as np
    from scipy.signal import resample_poly
except ImportError:
    print("test_soundtest: skipped, needs numpy and scipy")
    sys.exit(0)

root = Path(__file__).resolve().parents[2]
RATE = 44100


def write(path, x, rate):
    w = wave.open(str(path), "wb")
    w.setnchannels(2)
    w.setsampwidth(2)
    w.setframerate(rate)
    w.writeframes(np.clip(x, -32768, 32767).astype("<i2").tobytes())
    w.close()


def tone(freq, seconds, pan, decay=3.0):
    t = np.arange(int(seconds * RATE)) / RATE
    x = 8000 * np.sin(2 * np.pi * freq * t) * np.exp(-decay * t)
    return np.stack([x * (1 - pan), x * pan], axis=1)


with TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    # label, frequency, start, length, pan, decay
    plays = [("low", 220, 0.5, 1.0, 0.5, 3), ("mid", 440, 2.0, 1.0, 0.3, 3), ("high", 880, 3.5, 1.0, 0.7, 3),
             ("steady", 220, 5.0, 2.0, 0.5, 0), ("first", 880, 8.0, 0.15, 0.5, 0),
             ("again", 880, 8.2, 0.15, 0.5, 0)]
    a = np.zeros((9 * RATE, 2))
    b = np.zeros((9 * RATE, 2))
    slots = []
    for label, freq, at, seconds, pan, decay in plays:
        s = int(at * RATE)
        x = tone(freq, seconds, pan, decay)
        a[s:s + len(x)] += x
        b[s:s + len(x)] += tone(freq * (2 ** (1 / 12) if label == "high" else 1), seconds, pan,
                                decay) * 10 ** (2 / 20)
        slots.append({"label": label, "flow": label, "start": s, "end": s + len(x), "ended_by": "end"})
    b = np.concatenate([np.zeros((int(1.25 * RATE), 2)), b])
    write(tmp / "host.wav", a, RATE)
    write(tmp / "console.wav", resample_poly(b, 160, 147, axis=0), 48000)
    (tmp / "host.json").write_text(json.dumps({"rate": RATE, "frames": len(a), "slots": slots}))
    out = subprocess.run([sys.executable, str(root / "tools/soundtest/soundtest.py"), "compare",
                          str(tmp / "host.json"), str(tmp / "host.wav"), str(tmp / "console.wav"),
                          "--json", str(tmp / "rows.json")], capture_output=True, text=True, check=True)
    assert "b starts 1.25" in out.stdout, out.stdout
    rows = {r["label"]: r for r in json.loads((tmp / "rows.json").read_text())}
    for label in ("low", "mid", "steady", "first", "again"):
        r = rows[label]
        assert abs(r["at_b"] - r["at"] - 1.25) < 0.001, r
        assert r["corr"] > 0.99 and abs(r["level_db"] - 2) < 0.1, r
        assert r["spec_db"] < 0.5 and abs(r["balance_db"]) < 0.1, r
    # The sharp one ranks worst.
    assert rows["high"]["score"] > max(rows["low"]["score"], rows["mid"]["score"]) + 2, rows
print("test_soundtest: ok")
