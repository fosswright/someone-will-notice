#!/usr/bin/env python3
"""Verify the WAVs written by tools/sfx2wav and draw a waveform + spectrogram
PNG for each. Needs numpy and Pillow.

    python3 tools/sfxcheck.py build/sfx

Exit status is non-zero if any check fails. Checks:
  - format: 48 kHz, 16-bit PCM, expected channel count and length
  - clipping: no sample at full scale
  - level: peak within 0.5 dB of the synth's target (one-shots/loop)
  - DC: mean well under 1 % of full scale
  - one-shots: first sample near 0 (no step from silence; a fast attack
    after it is intended), last sample exactly 0 (the fade)
  - the loops (beds): the end->start step is no bigger than an ordinary step
"""
import os
import struct
import sys

import numpy as np
from PIL import Image, ImageDraw

RATE = 48000
# name: (seconds, target peak) -- mirrors k_len / k_peak in src/audio/sfx.c.
# Extra takes of an effect (NAME_2.wav, ...) are found on disk and held to
# the same expectations. SHOUT is 0.4 s or 0.65 s by SFX_SHOUT_STYLE.
EXPECT = {
    "BELL": (4.2, 0.89), "SPLASH": (0.7, 0.58), "SHOUT": ((0.4, 0.65), 0.70),
    "FOOTSTEP_GROUND": (0.12, 0.32), "FOOTSTEP_WATER": (0.24, 0.32),
    "CHOP": (0.32, 0.65), "MINE": (0.38, 0.60), "BUILD": (0.32, 0.50),
    "RALLY": (1.5, 0.58), "UI_MOVE": (0.035, 0.28), "UI_OK": (0.13, 0.38),
    "UI_BACK": (0.13, 0.38), "SURF_LOOP": (8.0, 0.50), "TIDE_TURN": (5.6, 0.55),
    "FLOOD_ROAR": (6.0, 0.50), "GURGLE": (0.9, 0.45), "DIG": (0.56, 0.60),
    "CUT": (0.22, 0.42), "RAKE": (0.54, 0.46), "GATHER": (0.3, 0.34),
    "WORK_BED": (5.0, 0.50), "BIRDS_UP": (1.4, 0.60), "WIND_LOOP": (6.0, 0.50),
    "FIRE_LOOP": (3.0, 0.50), "FIRE_OUT": (0.6, 0.45), "EAT": (0.28, 0.30),
    "PUT_DOWN": (0.18, 0.34),
}
LOOPS = ("SURF_LOOP", "FLOOD_ROAR", "WORK_BED", "WIND_LOOP", "FIRE_LOOP")


def read_wav(path):
    with open(path, "rb") as f:
        data = f.read()
    assert data[:4] == b"RIFF" and data[8:16] == b"WAVEfmt ", "not a WAV"
    fmt, ch, rate, _, _, bits = struct.unpack("<HHIIHH", data[20:36])
    assert data[36:40] == b"data"
    n = struct.unpack("<I", data[40:44])[0]
    pcm = np.frombuffer(data[44:44 + n], dtype="<i2").astype(np.int32)
    return fmt, ch, rate, bits, pcm.reshape(-1, ch)


def spectrogram(x, width, height):
    win = 1024
    hop = max(1, (len(x) - win) // width) if len(x) > win else 1
    xs = np.pad(x.astype(np.float64), (0, win))
    frames = [xs[i:i + win] * np.hanning(win) for i in range(0, len(x), hop)][:width]
    mag = np.abs(np.fft.rfft(np.array(frames), axis=1))
    db = 20 * np.log10(mag + 1e-3)
    db = np.clip((db - (db.max() - 80)) / 80, 0, 1)  # 80 dB range
    # log frequency axis, 50 Hz .. 20 kHz
    freqs = np.fft.rfftfreq(win, 1 / RATE)
    rows = np.geomspace(50, 20000, height)[::-1]
    idx = np.clip(np.searchsorted(freqs, rows), 0, len(freqs) - 1)
    img = (db[:, idx].T * 255).astype(np.uint8)
    im = Image.fromarray(img, "L").resize((width, height))
    return im


def draw(path_png, name, x, info):
    w, hw, hs = 900, 180, 220
    im = Image.new("RGB", (w, hw + hs + 20), (16, 20, 28))
    d = ImageDraw.Draw(im)
    # waveform: min/max per column
    cols = np.array_split(x.astype(np.float64) / 32768.0, w)
    mid = hw // 2
    for c, seg in enumerate(cols):
        if len(seg) == 0:
            continue
        lo, hi = seg.min(), seg.max()
        d.line([(c, mid - hi * mid), (c, mid - lo * mid)], fill=(120, 200, 255))
    d.line([(0, mid), (w, mid)], fill=(60, 70, 90))
    spec = spectrogram(x, w, hs).convert("RGB")
    im.paste(spec, (0, hw + 20))
    d.text((4, 2), f"{name}  {info}", fill=(255, 255, 255))
    d.text((4, hw + 4), "spectrogram, log freq 50 Hz (bottom) .. 20 kHz (top), 80 dB",
           fill=(200, 200, 200))
    for f in (100, 1000, 10000):
        y = hw + 20 + int(hs * (1 - np.log(f / 50) / np.log(20000 / 50)))
        d.line([(w - 30, y), (w, y)], fill=(255, 200, 80))
        d.text((w - 70, y - 10), f"{f}Hz", fill=(255, 200, 80))
    im.save(path_png)


def main():
    d = sys.argv[1] if len(sys.argv) > 1 else "build/sfx"
    fails = []
    jobs = []
    for name, spec in EXPECT.items():
        jobs.append((name, name, spec))
        k = 2
        while os.path.exists(os.path.join(d, f"{name}_{k}.wav")):
            jobs.append((f"{name}_{k}", name, spec))
            k += 1
    jobs.append(("MIX_DEMO", "MIX_DEMO", (12.0, None)))
    for name, kind, (secs, target) in jobs:
        path = os.path.join(d, name + ".wav")
        fmt, ch, rate, bits, pcm = read_wav(path)
        x = pcm[:, 0] if ch == 1 else pcm.mean(axis=1)
        n = len(pcm)
        peak = np.abs(pcm).max() / 32767.0
        clip = int((np.abs(pcm) >= 32767).sum())
        dc = abs(pcm.mean()) / 32767.0
        rms = np.sqrt((pcm.astype(np.float64) ** 2).mean()) / 32767.0
        problems = []
        want_ch = 2 if kind == "MIX_DEMO" else 1
        if (fmt, rate, bits, ch) != (1, RATE, 16, want_ch):
            problems.append(f"format {fmt}/{rate}/{bits}/{ch}")
        lens = secs if isinstance(secs, tuple) else (secs,)
        if n not in [int(round(x * RATE)) for x in lens]:
            problems.append(f"length {n} not in {lens}")
        if clip:
            problems.append(f"{clip} clipped samples")
        if target is not None and abs(20 * np.log10(peak / target)) > 0.5:
            problems.append(f"peak {peak:.3f} vs target {target}")
        if dc > 0.01:
            problems.append(f"DC {dc:.4f}")
        extra = ""
        if kind in LOOPS:
            steps = np.abs(np.diff(x))
            seam = abs(int(x[-1]) - int(x[0]))
            p99 = np.percentile(steps, 99)
            extra = f" seam step {seam} (median step {np.median(steps):.0f}, p99 {p99:.0f})"
            if seam > p99:
                problems.append("loop seam discontinuity")
        elif kind != "MIX_DEMO":
            first = abs(int(x[0])) / 32767.0
            extra = f" first {int(x[0])} tail {int(x[-1])}"
            if x[-1] != 0:
                problems.append("does not end at 0")
            if first > 0.02:
                problems.append(f"first sample {first:.2f} FS: a step from silence")
        info = (f"{n / RATE:.3f}s peak {20 * np.log10(peak):.1f} dBFS "
                f"rms {20 * np.log10(rms + 1e-9):.1f} dBFS clip {clip}{extra}")
        print(f"{'FAIL' if problems else 'ok  '} {name:16s} {info}"
              + (f"  <-- {'; '.join(problems)}" if problems else ""))
        if problems:
            fails.append(name)
        draw(os.path.join(d, name + ".png"), name, x, info)
    if fails:
        print("FAILED:", ", ".join(fails))
        return 1
    print("all WAV checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
