#!/usr/bin/env python3
"""Check the WAVs written by tools/music2wav and draw an overview PNG.
Needs numpy and Pillow.

    python3 tools/musiccheck.py build/music

Checks (exit non-zero on failure):
  - format: 48 kHz, 16-bit, stereo
  - no clipping: no sample at or near full scale in any file
  - the music stays under the effects: the stem's peak below -6 dBFS
  - silence: most of the ten minutes is silent (the long gaps)
  - the flood: once the roar has been at or above 45 for 4 s, the stem is silent
  - pieces: each PIECE_n.wav is 40-110 s and not silent
Draws MUSIC_OVERVIEW.png: the ten-minute stem's envelope over the roar
curve and music state, the full mix's envelope, and the stem's
spectrogram (0-4 kHz); plus PIECE_n.png, a spectrogram of each piece.
"""
import csv
import os
import struct
import sys

import numpy as np
from PIL import Image, ImageDraw

RATE = 48000


def read_wav(path):
    with open(path, "rb") as f:
        data = f.read()
    assert data[:4] == b"RIFF" and data[8:12] == b"WAVE", path
    ch = struct.unpack("<H", data[22:24])[0]
    rate = struct.unpack("<I", data[24:28])[0]
    bits = struct.unpack("<H", data[34:36])[0]
    size = struct.unpack("<I", data[40:44])[0]
    pcm = np.frombuffer(data[44:44 + size], dtype="<i2").astype(np.float64)
    return ch, rate, bits, pcm.reshape(-1, ch)


def db(x):
    return 20 * np.log10(max(x, 1e-9) / 32768.0)


def envelope(mono, win):
    n = len(mono) // win
    m = mono[: n * win].reshape(n, win)
    return np.sqrt((m ** 2).mean(axis=1)), np.abs(m).max(axis=1)


def spectrogram(mono, width, height, fmax=4000, nfft=4096):
    hop = max(1, (len(mono) - nfft) // width)
    win = np.hanning(nfft)
    cols = []
    for i in range(width):
        seg = mono[i * hop: i * hop + nfft]
        if len(seg) < nfft:
            seg = np.pad(seg, (0, nfft - len(seg)))
        cols.append(np.abs(np.fft.rfft(seg * win)))
    s = np.array(cols).T
    kmax = int(fmax * nfft / RATE)
    s = s[:kmax]
    s = 20 * np.log10(s + 1e-3)
    s = np.clip((s - (s.max() - 70)) / 70, 0, 1)
    img = (s[::-1] * 255).astype(np.uint8)
    im = Image.fromarray(img).resize((width, height), Image.BILINEAR)
    # a dark blue to pale yellow ramp
    a = np.asarray(im).astype(np.float64) / 255
    rgb = np.stack([40 + 215 * a ** 1.2, 30 + 200 * a, 60 + 120 * a ** 0.5 - 60 * a ** 3], axis=-1)
    return Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8))


def main():
    d = sys.argv[1] if len(sys.argv) > 1 else "build/music"
    fails = []
    files = sorted(f for f in os.listdir(d) if f.endswith(".wav"))
    data = {}
    for f in files:
        ch, rate, bits, pcm = read_wav(os.path.join(d, f))
        if (ch, rate, bits) != (2, RATE, 16):
            fails.append(f"{f}: format {ch}ch {rate} Hz {bits} bit")
        peak = np.abs(pcm).max()
        if peak >= 32000:
            fails.append(f"{f}: clipping (peak {peak:.0f})")
        data[f] = pcm
        mono = pcm.mean(axis=1)
        loud = np.sqrt((mono ** 2).mean())
        print(f"{f:22s} {len(pcm)/RATE:6.1f} s  peak {db(peak):6.1f} dBFS  rms {db(loud):6.1f} dBFS")

    stem = data["MUSIC_10MIN_STEM.wav"].mean(axis=1)
    mix = data["MUSIC_10MIN.wav"].mean(axis=1)
    speak = np.abs(data["MUSIC_10MIN_STEM.wav"]).max()
    if db(speak) > -6:
        fails.append(f"stem peak {db(speak):.1f} dBFS: the music is too loud for a bed under the effects")
    rms_s, _ = envelope(stem, RATE)
    quiet = (20 * np.log10(np.maximum(rms_s, 1e-9) / 32768) < -60).mean()
    print(f"silent seconds in the stem: {quiet*100:.0f} %")
    if quiet < 0.4:
        fails.append(f"only {quiet*100:.0f} % silence in ten minutes")
    rows = list(csv.DictReader(open(os.path.join(d, "MUSIC_10MIN.csv"))))
    roar = np.array([int(r["roar"]) for r in rows])
    state = np.array([int(r["state"]) for r in rows])
    gain = np.array([int(r["gain"]) for r in rows])
    n = min(len(roar), len(rms_s))
    # the fade takes a few seconds, so the roar must have been loud for 4 s
    loud_roar = [i for i in range(4, n) if min(roar[i - 4:i + 1]) >= 45]
    worst = max((db(rms_s[i]) for i in loud_roar), default=-120)
    print(f"stem rms once the roar has been >= 45 for 4 s: worst {worst:.1f} dBFS over {len(loud_roar)} s")
    if worst > -60:
        fails.append(f"music audible under a loud roar ({worst:.1f} dBFS)")
    active = rms_s[:n][state[:n] == 1]
    if len(active):
        print(f"stem rms while a piece plays: median {db(np.median(active)):.1f} dBFS")

    # Overview.
    W, H = 1200, 620
    img = Image.new("RGB", (W, H), (16, 20, 28))
    dr = ImageDraw.Draw(img)
    secs = len(stem) / RATE
    # stem envelope over roar
    top, h = 20, 160
    _, pk = envelope(stem, RATE // 10)
    xs = np.linspace(0, W - 1, len(pk))
    for x, p in zip(xs, pk):
        y = h * p / 32768.0 * 3
        dr.line([(x, top + h / 2 - y / 2), (x, top + h / 2 + y / 2)], fill=(120, 190, 240))
    for i in range(1, n):
        x0, x1 = (i - 1) / secs * W, i / secs * W
        dr.line([(x0, top + h - roar[i - 1] * h / 100), (x1, top + h - roar[i] * h / 100)],
                fill=(240, 110, 80), width=2)
        if state[i] == 1:
            dr.line([(x0, top + h + 3), (x1, top + h + 3)], fill=(140, 220, 140), width=3)
        if state[i] == 2:
            dr.line([(x0, top + h + 3), (x1, top + h + 3)], fill=(90, 130, 90), width=3)
    dr.text((6, 4), "music stem (x3) - blue; roar - red; piece playing - green bar", fill=(220, 220, 220))
    # full mix envelope
    top2 = top + h + 24
    _, pk2 = envelope(mix, RATE // 10)
    for x, p in zip(xs, pk2):
        y = 110 * p / 32768.0
        dr.line([(x, top2 + 55 - y / 2), (x, top2 + 55 + y / 2)], fill=(200, 200, 160))
    dr.text((6, top2 - 14), "full mix (surf, roar, shouts, bell, music) - true scale", fill=(220, 220, 220))
    # spectrogram
    top3 = top2 + 140
    sp = spectrogram(stem, W, H - top3 - 20)
    img.paste(sp, (0, top3))
    dr.text((6, top3 - 14), "stem spectrogram 0-4 kHz", fill=(220, 220, 220))
    for m in range(0, int(secs) + 1, 60):
        x = m / secs * W
        dr.line([(x, H - 18), (x, H - 12)], fill=(200, 200, 200))
        dr.text((x + 2, H - 14), f"{m//60}m", fill=(200, 200, 200))
    img.save(os.path.join(d, "MUSIC_OVERVIEW.png"))

    for f in files:
        if not f.startswith("PIECE_"):
            continue
        pcm = data[f]
        dur = len(pcm) / RATE
        if not (40 <= dur <= 110):
            fails.append(f"{f}: {dur:.1f} s long")
        if db(np.abs(pcm).max()) < -40:
            fails.append(f"{f}: silent")
        mono = pcm.mean(axis=1)
        im = Image.new("RGB", (1000, 330), (16, 20, 28))
        d2 = ImageDraw.Draw(im)
        _, pk = envelope(mono, RATE // 20)
        for x, p in zip(np.linspace(0, 999, len(pk)), pk):
            y = 80 * p / 32768.0 * 2
            d2.line([(x, 45 - y / 2), (x, 45 + y / 2)], fill=(120, 190, 240))
        im.paste(spectrogram(mono, 1000, 230), (0, 95))
        d2.text((4, 2), f"{f} {dur:.0f} s (waveform x2, spectrogram 0-4 kHz)", fill=(220, 220, 220))
        im.save(os.path.join(d, f.replace(".wav", ".png")))

    for m in fails:
        print("FAIL:", m)
    print("musiccheck:", "FAILED" if fails else "ok")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
