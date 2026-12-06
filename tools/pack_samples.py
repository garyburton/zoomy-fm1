#!/usr/bin/env python3
"""Pack a Zoomy sample pool (the "Frankenstein" zip) into the FM-1
sample bundle (format ZYS2), replicating the web app's factory-kit
construction in ../zoomy/src/lib/factory-kits.ts:

  sources  RT-234 Kit A/B (exact filenames, >=5 voices) then MRT-3B
           Kit1..20 (loose filenames, >=4 voices), in that order;
  kit N    uses source N % len(sources); Jazz leaves snare/hats to
           synth, Voice Percussion leaves snare to synth unless a
           clap/rim-like pool entry substitutes.

The bundle is what the FM-1's "samples" companion file holds. It is
user data (the pool samples are not ours to redistribute): run this
locally, upload the .bin to your own FM-1, never commit the result.

Encoding (per unique assigned sample, role = its largest use):
  mono mixdown with DC removal, trim at -50 dB of peak, resample to
  the voice rate (kick/toms 11025 Hz, the rest 22050 Hz), cap
  duration per voice, 25 ms raised-cosine end fade on one-shot
  samples; crash/open-hat/ride get a
  separately-coded looped tail (zero-crossing loop point in the
  last 80 ms, replayed with decaying gain on the device).
  4-bit ADPCM (IMA-style): step table from s=8, s += s//10 + 2
  (89 entries, index clamped 0..88, index adjust
  [-1,-1,-1,-1,2,4,6,8] by magnitude); the C decoder in
  app/zoomy_core.c implements exactly this - keep them in step.

Usage:
  pack_samples.py POOL.zip OUT.bin [--max-bytes N]
  pack_samples.py --verify BUNDLE.bin     decode-check a bundle
"""
import io
import struct
import sys
import wave
import zipfile
import zlib
from pathlib import Path

MAX_BUNDLE = 278528          # the FM-1 "samples" file room (flash data area)
HEADER_LEN = 32
ENTRY_LEN = 20

VOICES = ["kick", "tom1", "snare", "tom2", "closedHat",
          "tom3", "openHat", "crash", "extra1", "ride"]
# voice: (rate Hz, cap seconds, loop tail?)
PARAMS = {
    "kick":       (11025, 0.25, False),
    "tom1":       (11025, 0.30, False),
    "snare":      (22050, 0.20, False),
    "tom2":       (11025, 0.30, False),
    "closedHat":  (22050, 0.10, False),
    "tom3":       (11025, 0.35, False),
    "openHat":    (22050, 0.25, True),
    "crash":      (22050, 0.30, True),
    "extra1":     (22050, 0.20, False),
    "ride":       (22050, 0.30, True),
}
LOOP_SECONDS = 0.08

RT234_FILES = {
    "kit a": {"kick": "Kick.wav", "tom1": "Hi tom.wav", "snare": "Snare.wav",
              "tom2": "Mid Tom.wav", "closedHat": "Chh.wav", "tom3": "Low Tom.wav",
              "openHat": "Ohh.wav", "crash": "Crash.wav", "extra1": "Cowbell.wav",
              "ride": "Ride.wav"},
    "kit b": {"kick": "Kick.wav", "tom1": "Hi Tom.wav", "snare": "Snare.wav",
              "tom2": "Mid Tom.wav", "closedHat": "Chh.wav", "tom3": "Low Tom.wav",
              "openHat": "Ohh.wav", "crash": "Splash.wav", "extra1": "Handclap.wav",
              "ride": "Ride.wav"},
}
KIT_CATEGORIES = (
    ["Rock"] * 5 + ["R&B"] * 6 + ["Voice Percussion"] * 5 + ["Funk"] * 7
    + ["Zoom Classic"] * 6 + ["Hip Hop"] * 4 + ["Dance Groove"] * 5
    + ["Jazz"] * 5 + ["Pop"] * 6 + ["Hard Rock"] * 5 + ["Fusion"] * 6
    + ["World"] * 10
)


def segments(path):
    return [s.strip().lower() for s in path.replace("\\", "/").split("/") if s.strip()]


def base_name(path):
    parts = [p for p in path.replace("\\", "/").split("/") if p]
    return parts[-1] if parts else path


def stem(path):
    b = base_name(path).lower()
    for ext in (".wav", ".mp3", ".ogg", ".flac", ".aif", ".aiff"):
        if b.endswith(ext):
            return b[: -len(ext)]
    return b


def mrt_voice(name):
    """Voice detection from an MRT-3B filename (= factory-kits.ts)."""
    n = stem(name)
    if "open" in n:
        return "openHat"
    if "closed" in n or n == "hihat" or "hihat" in n:
        return "closedHat"
    if "kick" in n:
        return "kick"
    if "snare" in n:
        return "snare"
    if "tom" in n:
        if "3" in n:
            return "tom3"
        if "2" in n:
            return "tom2"
        return "tom1"
    if "crash" in n:
        return "crash"
    if "ride" in n:
        return "ride"
    if any(k in n for k in ("cowbell", "clap", "rim", "bell", "shaker",
                            "tambourine", "fx", "cup")):
        return "extra1"
    return None


def build_sources(pool):
    """pool: list of entry paths in upload order. (= buildSourceKits)"""
    sources = []
    for dir_name, files in RT234_FILES.items():
        voices = {}
        for entry in pool:
            if dir_name not in segments(entry):
                continue
            fn = base_name(entry)
            voice = next((v for v, f in files.items() if f.lower() == fn.lower()), None)
            if voice and voice not in voices:
                voices[voice] = entry
        if len(voices) >= 5:
            sources.append((f"RT-234 {dir_name}", voices))
    mrt = {}
    for entry in pool:
        seg = next((s for s in segments(entry)
                    if s.startswith("kit") and s[3:].isdigit()), None)
        if seg:
            mrt.setdefault(seg, []).append(entry)
    for seg in sorted(mrt, key=lambda s: int(s[3:])):
        voices = {}
        for entry in mrt[seg]:
            voice = mrt_voice(base_name(entry))
            if voice and voice not in voices:
                voices[voice] = entry
        if len(voices) >= 4:
            sources.append((f"MRT-3B {seg}", voices))
    return sources


def synth_only(category):
    if category == "Jazz":
        return {"snare", "closedHat", "openHat"}
    if category == "Voice Percussion":
        return {"snare"}
    return set()


def factory_assignments(pool, sources):
    """70 kits x 10 voices -> pool path or None (synth), = factoryKitFiles."""
    kits = []
    for index in range(70):
        category = KIT_CATEGORIES[index]
        _label, voices = sources[index % len(sources)]
        skip = synth_only(category)
        files = {v: p for v, p in voices.items() if v not in skip}
        if category == "Voice Percussion" and "snare" not in files:
            clap = next((e for e in pool
                         if any(k in base_name(e).lower()
                                for k in ("clap", "rim", "beatbox", "voice"))), None)
            if clap:
                files["snare"] = clap
        kits.append([files.get(v) for v in VOICES])
    return kits


# --------------------------------------------------------------- ADPCM ---
def step_table():
    steps, s = [], 8
    for _ in range(89):
        steps.append(s)
        s += s // 10 + 2
    return steps


STEPS = step_table()
IDX_ADJ = [-1, -1, -1, -1, 2, 4, 6, 8]


def ima_diff(step, nibble):
    diff = step >> 3
    mag = nibble & 7
    if mag & 4:
        diff += step
    if mag & 2:
        diff += step >> 1
    if mag & 1:
        diff += step >> 2
    return -diff if nibble & 8 else diff


def adpcm_encode(samples):
    """Greedy encoder: the nibble whose decoded value lands closest."""
    out = bytearray()
    pred = 0
    idx = 0
    nibbles = []
    for x in samples:
        step = STEPS[idx]
        diffs = []
        d = step >> 3
        diffs.append(d)
        diffs.append(d + (step >> 2))
        diffs.append(d + (step >> 1))
        diffs.append(d + (step >> 1) + (step >> 2))
        diffs.append(d + step)
        diffs.append(d + step + (step >> 2))
        diffs.append(d + step + (step >> 1))
        diffs.append(d + step + (step >> 1) + (step >> 2))
        best_nib, best_pred, best_err = 0, pred, 1 << 30
        for mag in range(8):
            dv = diffs[mag]
            c = pred + dv
            if c > 32767:
                c = 32767
            err = x - c
            if err < 0:
                err = -err
            if err < best_err:
                best_err, best_nib, best_pred = err, mag, c
            c = pred - dv
            if c < -32768:
                c = -32768
            err = x - c
            if err < 0:
                err = -err
            if err < best_err:
                best_err, best_nib, best_pred = err, mag | 8, c
        nibbles.append(best_nib)
        pred = best_pred
        idx += IDX_ADJ[best_nib & 7]
        if idx < 0:
            idx = 0
        elif idx > 88:
            idx = 88
    for i in range(0, len(nibbles), 2):
        lo = nibbles[i]
        hi = nibbles[i + 1] if i + 1 < len(nibbles) else 0
        out.append(lo | (hi << 4))
    return bytes(out)


def adpcm_decode(data, frames):
    out = []
    pred = 0
    idx = 0
    byte_i = 0
    high = False
    cur = 0
    for _ in range(frames):
        if not high:
            cur = data[byte_i] if byte_i < len(data) else 0
            byte_i += 1
            nib = cur & 15
            high = True
        else:
            nib = (cur >> 4) & 15
            high = False
        pred += ima_diff(STEPS[idx], nib)
        if pred > 32767:
            pred = 32767
        elif pred < -32768:
            pred = -32768
        out.append(pred)
        idx += IDX_ADJ[nib & 7]
        if idx < 0:
            idx = 0
        elif idx > 88:
            idx = 88
    return out


# ---------------------------------------------------------------- WAV ---
def decode_wav(raw):
    """(sample_rate, mono int16 list) from PCM WAV bytes."""
    with wave.open(io.BytesIO(raw)) as w:
        sr = w.getframerate()
        ch = w.getnchannels()
        sw = w.getsampwidth()
        n = w.getnframes()
        frames_raw = w.readframes(n)
    if sw == 1:
        vals = [(b - 128) * 256 for b in frames_raw]
    elif sw == 2:
        vals = list(struct.unpack(f"<{len(frames_raw) // 2}h", frames_raw))
    elif sw == 3:
        vals = []
        for i in range(0, len(frames_raw) - 2, 3):
            v = int.from_bytes(frames_raw[i:i + 3], "little", signed=True)
            vals.append(v >> 8)
    elif sw == 4:
        vals = list(struct.unpack(f"<{len(frames_raw) // 4}i", frames_raw))
        vals = [v >> 16 for v in vals]
    else:
        raise ValueError(f"unsupported sample width {sw}")
    if ch == 1:
        return sr, vals
    mono = []
    for i in range(0, len(vals) - ch + 1, ch):
        mono.append(sum(vals[i:i + ch]) // ch)
    return sr, mono


def prepare(raw, voice):
    """Decode, trim, resample, cap, (loop-split): (rate, head_adpcm,
    tail_adpcm_or_None, frames, head_frames)."""
    rate, cap_s, loop = PARAMS[voice]
    sr, mono = decode_wav(raw)
    if not mono:
        return rate, b"", None, 0, 0
    peak = max(abs(x) for x in mono)
    if peak == 0:
        return rate, b"", None, 0, 0
    thr = peak * 0.003
    first = next(i for i, x in enumerate(mono) if abs(x) > thr)
    last = len(mono) - 1 - next(i for i, x in enumerate(reversed(mono)) if abs(x) > thr)
    seg = mono[first:last + 1]
    mean = sum(seg) / len(seg)         # drum-machine WAVs carry DC bias;
    if mean != 0.0:                    # removing it here (and fading the
        seg = [int(x - mean) for x in seg]   # end) is what stops end clicks
    out_len = min(len(seg) * rate // sr, int(rate * cap_s))
    if out_len <= 0:
        return rate, b"", None, 0, 0
    out = []
    step = sr / rate
    for i in range(out_len):
        pos = i * step
        j = int(pos)
        frac = pos - j
        a = seg[j]
        b = seg[j + 1] if j + 1 < len(seg) else a
        out.append(int(a + (b - a) * frac))
    # normalize to -1 dBFS of the *seg* peak (resampled peak <= seg peak)
    pk = max(abs(x) for x in out) or 1
    gain = (32767 * 0.89) / pk
    if gain != 1.0:
        out = [max(-32768, min(32767, int(x * gain))) for x in out]
    if loop and out_len > int(rate * cap_s * 0.5):
        loop_len = int(rate * LOOP_SECONDS)
        want = out_len - loop_len
        lo = max(0, want - int(rate * 0.01))
        hi = min(out_len - 1, want + int(rate * 0.01))
        split = min(range(lo, hi + 1), key=lambda i: abs(out[i]))
        head = adpcm_encode(out[:split])
        tail = adpcm_encode(out[split:])
        return rate, head, tail, out_len, split
    fade = min(int(rate * 0.025), out_len // 5)
    if fade > 1:                       # raised cosine to zero: no end click
        import math
        for i in range(fade):
            g = 0.5 * (1.0 + math.cos(math.pi * i / fade))
            out[out_len - fade + i] = int(out[out_len - fade + i] * g)
    return rate, adpcm_encode(out), None, out_len, out_len


# -------------------------------------------------------------- bundle ---
def load_pool(zpath):
    """(order-preserving entry list, reader(path)->bytes) for zip or dir."""
    p = Path(zpath)
    if p.is_dir():
        entries = sorted(str(f.relative_to(p.parent)) for f in p.rglob("*") if f.is_file())
        root = p.parent

        def read(path):
            return (root / path).read_bytes()
        return entries, read
    zf = zipfile.ZipFile(p)
    entries = [n for n in zf.namelist() if not n.endswith("/")]
    return entries, zf.read


def pack(zpath, out_path, max_bytes=MAX_BUNDLE):
    pool, read = load_pool(zpath)
    sources = build_sources(pool)
    if not sources:
        print("error: no source kits found in the pool "
              "(need RT-234 Kit A/B and/or MRT-3B KitN folders)", file=sys.stderr)
        return 1
    print("sources:", ", ".join(f"{label}({len(v)})" for label, v in sources))
    kits = factory_assignments(pool, sources)

    # role per unique path: the use with the largest rate*cap product
    role = {}
    order = []
    for kit in kits:
        for vi, path in enumerate(kit):
            if path is None:
                continue
            voice = VOICES[vi]
            rate, cap_s, _loop = PARAMS[voice]
            if path not in role:
                role[path] = voice
                order.append(path)
            else:
                cur = PARAMS[role[path]]
                if rate * cap_s > cur[0] * cur[1]:
                    role[path] = voice

    entries = []          # (data_off_rel, frames, head_frames, head_bytes, rate, flags)
    blobs = []
    index_of = {}
    data_rel = 0
    for path in order:
        voice = role[path]
        try:
            rate, head, tail, frames, head_frames = prepare(read(path), voice)
        except (wave.Error, EOFError, struct.error) as e:
            print(f"error: cannot decode {path}: {e}", file=sys.stderr)
            return 1
        blob = head + (tail or b"")
        index_of[path] = len(entries)
        flags = 1 if tail is not None else 0
        entries.append((data_rel, frames, head_frames, len(head), rate, flags))
        blobs.append(blob)
        data_rel += len(blob)
        print(f"  [{len(entries)-1:3d}] {voice:10s} {frames:6d}f @{rate} "
              f"loop={bool(tail)} {base_name(path)}")
    data = b"".join(blobs)
    kit_table = []
    for kit in kits:
        for path in kit:
            kit_table.append(-1 if path is None else index_of[path])
    n_samples = len(entries)
    data_off = HEADER_LEN + ENTRY_LEN * n_samples + 2 * len(kit_table)
    total = data_off + len(data)
    header = struct.pack("<4sHHHHIII8x", b"ZYS2", 2, 70, n_samples, 0,
                         data_off, total, zlib.crc32(data) & 0xFFFFFFFF)
    assert len(header) == HEADER_LEN
    sample_table = b"".join(
        struct.pack("<IIIIHH", off, frames, head_frames, head_bytes, rate, flags)
        for (off, frames, head_frames, head_bytes, rate, flags) in entries)
    kit_bytes = struct.pack(f"<{len(kit_table)}h", *kit_table)
    bundle = header + sample_table + kit_bytes + data
    assert len(bundle) == total
    print(f"bundle: {n_samples} samples, 70 kits, {total} bytes "
          f"({total/1024:.0f} KiB) of {max_bytes} budget")
    if total > max_bytes:
        print(f"error: bundle exceeds the FM-1 samples file room by "
              f"{total - max_bytes} bytes", file=sys.stderr)
        return 1
    Path(out_path).write_bytes(bundle)
    print(f"wrote {out_path}")
    return 0


def verify(path):
    raw = Path(path).read_bytes()
    magic, ver, kit_count, n_samples, _r, data_off, total, crc = struct.unpack(
        "<4sHHHHIII8x", raw[:HEADER_LEN])
    if magic != b"ZYS2" or ver != 2:
        print("verify: bad magic/version", file=sys.stderr)
        return 1
    if total != len(raw) or zlib.crc32(raw[data_off:]) & 0xFFFFFFFF != crc:
        print("verify: length/CRC mismatch", file=sys.stderr)
        return 1
    worst = 0.0
    worst_end = 0.0
    for i in range(n_samples):
        off, frames, head_frames, head_bytes, rate, flags = struct.unpack_from(
            "<IIIIHH", raw, HEADER_LEN + ENTRY_LEN * i)
        blob = raw[data_off + off:]
        head = adpcm_decode(blob[:head_bytes], head_frames)
        peak = max((abs(x) for x in head), default=0)
        if frames and peak == 0:
            print(f"verify: sample {i} decodes silent", file=sys.stderr)
            return 1
        if adpcm_encode(head) != blob[:head_bytes]:
            print(f"verify: sample {i} re-encode differs (encoder/decoder mismatch)", file=sys.stderr)
            return 1
        if flags & 1:
            tail = adpcm_decode(blob[head_bytes:], frames - head_frames)
            if adpcm_encode(tail) != blob[head_bytes:head_bytes + ((frames - head_frames + 1) // 2)]:
                print(f"verify: sample {i} tail re-encode differs", file=sys.stderr)
                return 1
            worst = max(worst, abs(tail[0]) / 32768 if tail else 0)
        elif head:
            worst_end = max(worst_end, abs(head[-1]) / 32768)
    print(f"verify ok: {kit_count} kits, {n_samples} samples, "
          f"loop-entry max {worst*32768:.0f}, worst sample-end {worst_end:.4f} FS")
    if worst_end > 0.02:
        print("verify: a sample ends loud (click risk)", file=sys.stderr)
        return 1
    return 0


def main(argv):
    if len(argv) >= 3 and argv[1] == "--verify":
        return verify(argv[2])
    if len(argv) < 3:
        print(__doc__, file=sys.stderr)
        return 2
    max_bytes = MAX_BUNDLE
    if "--max-bytes" in argv:
        i = argv.index("--max-bytes")
        max_bytes = int(argv[i + 1])
        argv = argv[:i] + argv[i + 2:]
    return pack(argv[1], argv[2], max_bytes)


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
