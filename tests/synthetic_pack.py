#!/usr/bin/env python3
"""Make a tiny synthetic Frankenstein-style zip for the tests:
RT-234 Kit A (exact filenames) + MRT-3B Kit1 (loose filenames),
filled with deterministic sine/noise bursts. Usage:

    synthetic_pack.py OUT.zip

tests/run_tests.sh packs it with tools/pack_samples.py and plays
the bundle back through tests/test_core.c.
"""
import io
import math
import random
import sys
import wave
import zipfile


def wav_bytes(kind, sr=44100, dur=0.2):
    rng = random.Random(1234)
    n = int(sr * dur)
    frames = bytearray()
    for i in range(n):
        t = i / sr
        env = math.exp(-t * 8)
        if kind == "kick":
            v = math.sin(2 * math.pi * (50 + 60 * math.exp(-t * 30)) * t) * env
        elif kind == "noise":
            v = rng.uniform(-1, 1) * env
        elif kind == "hat":
            v = rng.uniform(-1, 1) * math.exp(-t * 40)
        elif kind == "tone":
            v = math.sin(2 * math.pi * 440 * t) * env
        else:
            v = math.sin(2 * math.pi * 880 * t) * env * 0.5
        s = int(max(-1, min(1, v)) * 26000)
        frames += s.to_bytes(2, "little", signed=True) * 2
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(sr)
        w.writeframes(bytes(frames))
    return buf.getvalue()


def main():
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    kit_a = {"Kick.wav": "kick", "Snare.wav": "noise", "Chh.wav": "hat",
             "Ohh.wav": "hat", "Hi tom.wav": "tone", "Mid Tom.wav": "tone",
             "Low Tom.wav": "tone", "Crash.wav": "noise", "Ride.wav": "tone",
             "Cowbell.wav": "tone"}
    mrt1 = {"kick.wav": "kick", "snare.wav": "noise", "closedhat.wav": "hat",
            "tom1.wav": "tone", "crash.wav": "noise", "cowbell.wav": "tone"}
    with zipfile.ZipFile(sys.argv[1], "w") as z:
        for name, kind in kit_a.items():
            dur = 0.6 if name in ("Crash.wav", "Ride.wav") else 0.2
            z.writestr(f"Pack/Kit A/{name}", wav_bytes(kind, dur=dur))
        for name, kind in mrt1.items():
            z.writestr(f"Pack/MRT-3B/Kit1/{name}", wav_bytes(kind))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
