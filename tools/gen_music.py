#!/usr/bin/env python3
"""
Cover Flow PSP - background music, synthesized (all original).

Five calm stations for the menu, each about 2.5 minutes and made to loop:
  Aqua    warm pads in D, water drops and a slow ocean swell
  Zen     singing bowls, a low drone, koto-like plucks and wind
  Drift   soft electric piano and pads, a gentle home-screen feel
  Nebula  wide Lydian pads with shimmering bells in long echoes
  Rain    rain on the window, mellow keys and a warm pad
and a 28-second loop for the XMB (SND0.AT3).

Writes data/music/*.mp3 (needs ffmpeg) and assets/SND0.AT3 (needs atracdenc,
the ATRAC3 encoder that ships with pop-fe; pass its path with --atracdenc).
Needs numpy and scipy.
"""
import argparse, os, subprocess, sys, wave
from pathlib import Path

import numpy as np
from scipy import signal

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
SR = 44100
CACHE = HERE / "cache" / "music"


def mtof(m):
    return 440.0 * 2 ** ((np.asarray(m, dtype=np.float64) - 69) / 12.0)


def tt(d):
    return np.arange(int(d * SR)) / SR


class Mix:
    def __init__(self, seconds):
        self.buf = np.zeros((int(seconds * SR) + SR * 8, 2))

    def add(self, start, sig, pan=0.0, gain=1.0):
        """sig mono (n,) or stereo (n,2); pan -1..1 for mono"""
        i = int(start * SR)
        if sig.ndim == 1:
            l, r = np.cos((pan + 1) * np.pi / 4), np.sin((pan + 1) * np.pi / 4)
            sig = np.stack([sig * l, sig * r], axis=1) * 1.414
        if i < 0:                       # starts before the track: drop the early part
            sig = sig[-i:]
            i = 0
        n = min(len(sig), len(self.buf) - i)
        if n > 0:
            self.buf[i:i + n] += sig[:n] * gain


def lowpass(x, fc, order=2):
    sos = signal.butter(order, min(fc, SR * 0.45), "low", fs=SR, output="sos")
    return signal.sosfilt(sos, x, axis=0)


def highpass(x, fc, order=2):
    sos = signal.butter(order, fc, "high", fs=SR, output="sos")
    return signal.sosfilt(sos, x, axis=0)


def bandpass(x, lo, hi, order=2):
    sos = signal.butter(order, [lo, hi], "band", fs=SR, output="sos")
    return signal.sosfilt(sos, x, axis=0)


def env_ar(n, att, rel, total=None):
    t = np.arange(n) / SR
    d = n / SR
    e = np.minimum(t / max(att, 1e-4), 1.0)
    return e * np.clip((d - t) / max(rel, 1e-4), 0, 1)


def saw(f, t, phase=0.0):
    ph = f * t + phase
    return 2 * (ph - np.floor(ph + 0.5))


# ------------------------------------------------------------------ instruments

def pad(notes, dur, rng, bright=1400, att=2.5, rel=3.0, detune=7):
    t = tt(dur)
    out = np.zeros((len(t), 2))
    for m in notes:
        f = mtof(m)
        for ch, sgn in ((0, -1), (1, 1)):
            for k, cents in enumerate((0, detune * sgn, -detune * 0.5 * sgn)):
                ff = f * 2 ** (cents / 1200)
                out[:, ch] += saw(ff, t, rng.random()) * (0.5 if k else 0.7)
    out = lowpass(out, bright, 2) / max(1, len(notes))
    return out * env_ar(len(t), att, rel)[:, None] * 0.35


def epiano(m, dur, vel=1.0, soft=1.0):
    t = tt(dur)
    f = mtof(m)
    idx = (1.8 * np.exp(-t / 0.4) + 0.25) * soft
    car = np.sin(2 * np.pi * f * t + idx * np.sin(2 * np.pi * f * t))
    tine = np.sin(2 * np.pi * f * 7.0 * t) * np.exp(-t / 0.03) * 0.12 * soft
    e = np.minimum(t / 0.004, 1) * np.exp(-t / (1.4 + 120 / f))
    rel = np.clip((dur - t) / 0.3, 0, 1)
    return (car + tine) * e * rel * vel * 0.3


def bell(m, dur, tau=1.2, partials=((1, 1.0), (2.0, 0.35), (3.01, 0.12), (4.2, 0.06), (5.43, 0.04))):
    t = tt(dur)
    f = mtof(m)
    y = sum(a * np.sin(2 * np.pi * f * r * t) * np.exp(-t * r ** 0.6 / tau) for r, a in partials)
    return y * np.minimum(t / 0.002, 1) * 0.25


def bowl(m, dur, rng):
    t = tt(dur)
    f = mtof(m)
    y = np.zeros((len(t), 2))
    for r, a, tau in ((1, 1.0, 9.0), (2.71, 0.55, 6.0), (5.15, 0.3, 3.5), (8.43, 0.15, 2.0)):
        beat = 0.6 + rng.random() * 1.5
        ph = rng.random() * 6.28            # same phase both sides: full on small speakers
        for ch in (0, 1):
            y[:, ch] += a * np.sin(2 * np.pi * f * r * t + ph) * (0.75 + 0.25 * np.sin(2 * np.pi * beat * t + ch)) * np.exp(-t / tau)
    strike = lowpass(rng.standard_normal(len(t)) * np.exp(-t / 0.01), 3000, 1) * 0.15
    y += strike[:, None]
    return y * np.minimum(t / 0.004, 1)[:, None] * 0.22


def pluck(m, dur, rng, damp=0.996, bright=3500):
    """Karplus-Strong string, a koto-ish pluck"""
    f = mtof(m)
    n = int(dur * SR)
    N = max(2, int(SR / f))
    exc = np.zeros(n)
    burst = lowpass(rng.uniform(-1, 1, N), bright, 1)
    exc[:N] = burst
    a = np.zeros(N + 2)
    a[0] = 1
    a[N] = -damp / 2
    a[N + 1] = -damp / 2
    y = signal.lfilter([1.0], a, exc)
    y = y * np.clip((dur - tt(dur)) / 0.2, 0, 1)
    return lowpass(y, bright * 1.5, 1) * 0.5


def drop(f0, rng):
    """a water drop: a bubble whose pitch rises as it closes"""
    d = 0.16
    t = tt(d)
    f = f0 * np.exp(t / 0.045)
    ph = np.cumsum(f) / SR
    y = np.sin(2 * np.pi * ph) * np.exp(-t / 0.035) * np.minimum(t / 0.001, 1)
    return y * 0.5


def noise_bed(dur, rng, lo, hi, lfo_period=0.0, depth=0.0, gain=1.0):
    n = int(dur * SR)
    x = rng.standard_normal((n, 2))
    x = bandpass(x, lo, hi, 2)
    if lfo_period:
        t = tt(dur)
        sw = (0.5 + 0.5 * np.sin(2 * np.pi * t / lfo_period + rng.random() * 6)) ** 2
        sw2 = (0.5 + 0.5 * np.sin(2 * np.pi * t / (lfo_period * 1.37) + rng.random() * 6)) ** 2
        x[:, 0] *= (1 - depth) + depth * sw
        x[:, 1] *= (1 - depth) + depth * sw2
    return x * gain


def echo(x, delay, fb=0.45, taps=6, pingpong=True):
    out = x.copy()
    d = int(delay * SR)
    g = 1.0
    for k in range(1, taps + 1):
        g *= fb
        sh = np.zeros_like(x)
        if k * d >= len(x):
            break
        src = x[:-k * d] if k * d else x
        if pingpong and x.ndim == 2 and k % 2:
            src = src[:, ::-1]
        sh[k * d:] = src
        out += sh * g
    return out


def reverb(x, seconds=3.5, wet=0.35, seed=1, damp=4500):
    r = np.random.default_rng(seed)
    n = int(seconds * SR)
    t = np.arange(n) / SR
    ir = r.standard_normal((n, 2)) * np.exp(-t / (seconds / 6.5))[:, None]
    ir = lowpass(ir, damp, 1)
    ir[: int(0.012 * SR)] *= np.linspace(0, 1, int(0.012 * SR))[:, None]
    ir /= np.sqrt(np.sum(ir ** 2, axis=0, keepdims=True))
    wetsig = np.stack([signal.fftconvolve(x[:, c], ir[:, c])[: len(x)] for c in (0, 1)], axis=1)
    return x * (1 - wet * 0.5) + wetsig * wet


def master(x, seconds, fade_in=2.5, fade_out=6.0, target_rms=0.085):
    n = int(seconds * SR)
    x = x[:n].copy()
    x = highpass(x, 28, 2)
    rms = np.sqrt(np.mean(x ** 2)) + 1e-9
    x *= target_rms / rms
    x = np.tanh(x * 1.1) / 1.1                     # gentle limiting
    pk = np.max(np.abs(x))
    if pk > 0.89:
        x *= 0.89 / pk
    t = np.arange(n) / SR
    fade = np.minimum(t / fade_in, 1) * np.clip((seconds - t) / fade_out, 0, 1)
    return x * fade[:, None]


# ------------------------------------------------------------------ the stations

def aqua(seconds=150):
    rng = np.random.default_rng(11)
    mx = Mix(seconds)
    chords = [[50, 57, 61, 64, 66], [47, 54, 57, 62, 64], [43, 50, 54, 59, 61], [45, 52, 57, 59, 62]]
    roots = [38, 35, 31, 33]
    L = 9.0
    k = 0
    while k * L < seconds:
        c = k % 4
        mx.add(k * L - 1.5, pad(chords[c], L + 4, rng, bright=1300, att=3, rel=3.5), gain=0.9)
        mx.add(k * L, np.sin(2 * np.pi * mtof(roots[c]) * tt(L)) * env_ar(int(L * SR), 1.5, 2.5) * 0.18)
        # a quiet bell arpeggio at each chord change
        for j, m in enumerate(sorted(chords[c])[-3:]):
            mx.add(k * L + 0.4 + j * 0.45, bell(m + 12, 4.0, 1.6), pan=rng.uniform(-0.6, 0.6), gain=0.35)
        k += 1
    # water drops in D major pentatonic
    pent = [74, 76, 78, 81, 83, 86, 88]
    tm = 1.0
    while tm < seconds - 3:
        f0 = mtof(rng.choice(pent)) * 0.62
        mx.add(tm, drop(f0, rng), pan=rng.uniform(-0.9, 0.9), gain=rng.uniform(0.15, 0.32))
        tm += rng.exponential(1.4) + 0.2
    mx.add(0, noise_bed(seconds + 4, rng, 120, 900, lfo_period=9.0, depth=0.85, gain=0.05))
    mx.add(0, noise_bed(seconds + 4, rng, 2500, 7000, lfo_period=9.0, depth=0.9, gain=0.008))
    y = reverb(lowpass(mx.buf, 7500, 1), 4.0, 0.4, seed=2)
    return master(y, seconds)


def zen(seconds=150):
    rng = np.random.default_rng(22)
    mx = Mix(seconds)
    t = tt(seconds + 4)
    drone = (np.sin(2 * np.pi * mtof(33) * t) * 0.6 + np.sin(2 * np.pi * mtof(40) * t) * 0.35
             + np.sin(2 * np.pi * mtof(45) * t + 0.4 * np.sin(2 * np.pi * 0.07 * t)) * 0.2)
    drone *= 0.7 + 0.3 * np.sin(2 * np.pi * t / 13.0)
    mx.add(0, drone * 0.07)
    tm = 0.5
    while tm < seconds - 6:
        mx.add(tm, bowl(rng.choice([45, 50, 52, 57]), 12.0, rng), gain=0.8)
        tm += rng.uniform(7, 11)
    pent = [57, 60, 62, 64, 67, 69, 72, 74]
    tm = 4.0
    while tm < seconds - 8:
        start = rng.integers(0, 4)
        phrase = [pent[min(len(pent) - 1, start + int(s))] for s in np.cumsum(rng.choice([0, 1, 2, -1], size=rng.integers(3, 6)))]
        for j, m in enumerate(phrase):
            mx.add(tm + j * rng.uniform(0.45, 0.8), pluck(m, 3.5, rng), pan=rng.uniform(-0.5, 0.5), gain=0.55)
        tm += rng.uniform(7, 12)
    tm = 20.0
    while tm < seconds - 6:          # a wind chime now and then
        for j in range(rng.integers(3, 6)):
            mx.add(tm + j * rng.uniform(0.08, 0.3), bell(rng.choice([93, 96, 98, 100, 103]), 3.0, 0.9),
                   pan=rng.uniform(-0.8, 0.8), gain=0.12)
        tm += rng.uniform(25, 40)
    mx.add(0, noise_bed(seconds + 4, rng, 250, 1400, lfo_period=11.0, depth=0.9, gain=0.035))
    y = reverb(mx.buf, 5.0, 0.45, seed=3, damp=3800)
    return master(y, seconds)


def drift(seconds=150):
    rng = np.random.default_rng(33)
    mx = Mix(seconds)
    chords = [[53, 57, 60, 64, 67], [52, 55, 59, 62, 66], [50, 53, 57, 60, 64], [48, 55, 57, 62, 64]]
    roots = [41, 40, 38, 36]
    L = 60 / 66 * 8
    k = 0
    while k * L < seconds:
        c = k % 4
        cyc = k // 4
        base = k * L
        mx.add(base - 1, pad(chords[c], L + 3, rng, bright=1100, att=2.5, rel=3), gain=0.7)
        mx.add(base, np.sin(2 * np.pi * mtof(roots[c]) * tt(L)) * env_ar(int(L * SR), 0.6, 1.5) * 0.2)
        # soft keys: the chord, slightly strummed, then a couple of broken notes
        for j, m in enumerate(chords[c]):
            mx.add(base + j * 0.03, epiano(m, 4.5, 0.55, 0.8), pan=(j - 2) * 0.15)
        beat = 60 / 66
        for j, step in enumerate((2, 3, 5, 6)):
            if rng.random() < 0.7:
                mx.add(base + step * beat, epiano(rng.choice(chords[c][2:]) + 12, 2.5, 0.28, 0.6), pan=rng.uniform(-0.4, 0.4))
        if cyc in (1, 3):           # bells in some passes
            for j in range(4):
                mx.add(base + j * beat * 2 + 0.2, bell(chords[c][(j + 2) % 5] + 24, 3.5, 1.0), pan=rng.uniform(-0.7, 0.7), gain=0.2)
        if cyc == 2:                # a simple melody once
            mel = {0: [76, 74], 1: [71, 74], 2: [72, 69], 3: [67, 69]}[c]
            for j, m in enumerate(mel):
                mx.add(base + j * beat * 4, epiano(m, 3.5, 0.5, 0.9), pan=0.1)
        k += 1
    y = reverb(mx.buf, 3.0, 0.32, seed=4)
    return master(y, seconds)


def nebula(seconds=150):
    rng = np.random.default_rng(44)
    mx = Mix(seconds)
    chords = [[36, 48, 55, 59, 64, 66], [36, 50, 57, 62, 66, 69], [36, 47, 55, 59, 62, 66], [36, 45, 52, 57, 60, 64]]
    L = 10.0
    k = 0
    while k * L < seconds:
        p = pad(chords[k % 4], L + 5, rng, bright=2200, att=4, rel=4.5, detune=11)
        tp = tt(L + 5)
        sweep = 0.55 + 0.45 * np.sin(2 * np.pi * tp / 17 + k)
        mx.add(k * L - 2, p * sweep[:, None], gain=0.9)
        k += 1
    t = tt(seconds + 4)
    sub = np.sin(2 * np.pi * mtof(24) * t) * (0.6 + 0.4 * np.sin(2 * np.pi * t / 8.0)) * 0.12
    mx.add(0, sub)
    lyd = [72, 74, 76, 78, 79, 81, 83, 84, 86, 88]
    sh = Mix(seconds)
    tm = 2.0
    while tm < seconds - 6:
        sh.add(tm, bell(rng.choice(lyd) + 12, 4.0, 1.3), pan=rng.uniform(-0.8, 0.8), gain=rng.uniform(0.12, 0.25))
        tm += rng.exponential(1.8) + 0.4
    mx.buf += echo(sh.buf, 0.62, 0.55, 7)
    mx.add(0, noise_bed(seconds + 4, rng, 3000, 9000, lfo_period=13.0, depth=0.95, gain=0.012))
    y = reverb(mx.buf, 6.0, 0.5, seed=5, damp=5000)
    return master(y, seconds)


def rain(seconds=150):
    rng = np.random.default_rng(55)
    mx = Mix(seconds)
    bed = noise_bed(seconds + 4, rng, 1800, 9000, gain=0.018)
    bed += noise_bed(seconds + 4, rng, 300, 1500, lfo_period=17, depth=0.4, gain=0.015)
    n = len(bed)
    clicks = np.zeros((n, 2))
    idx = rng.integers(0, n, size=int(seconds * 60))
    clicks[idx, rng.integers(0, 2, size=len(idx))] = rng.uniform(0.2, 1, size=len(idx))
    clicks = bandpass(clicks, 2000, 7000, 1) * 0.08
    mx.add(0, bed + clicks)
    chords = [[51, 58, 62, 65, 67], [48, 55, 58, 62, 63], [44, 51, 55, 60, 63], [46, 53, 56, 60, 65]]
    roots = [39, 36, 32, 34]
    L = 8.0
    pent = [63, 65, 67, 70, 72, 75, 77]
    k = 0
    while k * L < seconds:
        c = k % 4
        mx.add(k * L - 1, pad(chords[c], L + 3, rng, bright=900, att=2.5, rel=3), gain=0.65)
        mx.add(k * L, np.sin(2 * np.pi * mtof(roots[c]) * tt(L)) * env_ar(int(L * SR), 0.8, 2.0) * 0.15)
        for j, m in enumerate(chords[c][1:]):
            mx.add(k * L + j * 0.05, epiano(m, 4.0, 0.35, 0.5), pan=(j - 1.5) * 0.2)
        tm = k * L + rng.uniform(1.5, 3)
        while tm < (k + 1) * L - 1:
            mx.add(tm, epiano(rng.choice(pent), 3.0, 0.42, 0.55), pan=rng.uniform(-0.3, 0.3))
            tm += rng.uniform(1.6, 3.2)
        k += 1
    y = reverb(lowpass(mx.buf, 8000, 1), 3.5, 0.35, seed=6)
    return master(y, seconds)


def xmb_theme(seconds=28.0):
    """the XMB loop: a short, warm phrase that loops cleanly"""
    rng = np.random.default_rng(66)
    mx = Mix(seconds + 4)
    chords = [[53, 57, 60, 64, 67], [50, 53, 57, 60, 64], [46, 53, 57, 60, 65], [48, 55, 57, 60, 64]]
    roots = [41, 38, 34, 36]
    L = seconds / 4
    for c in range(4):
        base = c * L
        mx.add(base - 0.8, pad(chords[c], L + 2, rng, bright=1200, att=1.5, rel=2), gain=0.7)
        mx.add(base, np.sin(2 * np.pi * mtof(roots[c]) * tt(L)) * env_ar(int(L * SR), 0.3, 1.0) * 0.2)
        for j, m in enumerate(chords[c]):
            mx.add(base + j * 0.04, epiano(m, 4.0, 0.5, 0.8), pan=(j - 2) * 0.15)
        for j in range(3):
            mx.add(base + 1.2 + j * 1.6, bell(chords[c][(j + 2) % 5] + 24, 3.0, 0.9), pan=rng.uniform(-0.6, 0.6), gain=0.2)
    y = reverb(mx.buf, 2.5, 0.3, seed=7)
    # fold the reverb tail back onto the start so the loop is seamless
    n = int(seconds * SR)
    tail = y[n:n + int(3 * SR)]
    y = y[:n].copy()
    y[: len(tail)] += tail
    y = highpass(y, 30, 2)
    y *= 0.11 / (np.sqrt(np.mean(y ** 2)) + 1e-9)
    y = np.tanh(y * 1.1) / 1.1
    y *= 0.85 / max(0.85, np.max(np.abs(y)))
    return y


STATIONS = [("Aqua", aqua), ("Zen", zen), ("Drift", drift), ("Nebula", nebula), ("Rain", rain)]


def write_wav(path, x):
    d = (np.clip(x, -1, 1) * 32767).astype("<i2")
    with wave.open(str(path), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes(d.tobytes())


def oma_to_at3(oma_path, at3_path):
    """atracdenc writes ATRAC3 in an OMA ("EA3") file; the XMB wants a RIFF/WAVE .AT3
    (format tag 0x270). Same frames, different wrapper."""
    import struct
    b = Path(oma_path).read_bytes()
    if b[:3] != b"EA3":
        raise SystemExit("not an OMA file")
    head = struct.unpack(">H", b[4:6])[0]
    if b[32] != 0:
        raise SystemExit("not ATRAC3")
    params = (b[33] << 16) | (b[34] << 8) | b[35]
    rate = [32000, 44100, 48000, 88200, 96000][(params >> 13) & 7]
    js = (params >> 17) & 1
    block = (params & 0x3FF) * 8
    frames = b[head:]
    frames = frames[: len(frames) // block * block]
    nsamples = len(frames) // block * 1024
    fmt = struct.pack("<HHIIHHH", 0x270, 2, rate, rate * block // 1024, block, 0, 14)
    fmt += struct.pack("<HIHHHH", 1, 0x1000, js, js, 1, 0)
    fact = struct.pack("<II", nsamples, 0)
    body = (b"WAVE" + b"fmt " + struct.pack("<I", len(fmt)) + fmt + b"fact" + struct.pack("<I", len(fact)) + fact
            + b"data" + struct.pack("<I", len(frames)) + frames)
    Path(at3_path).write_bytes(b"RIFF" + struct.pack("<I", len(body)) + body)
    return rate, block, js, nsamples


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--atracdenc", help="path to atracdenc.exe (ships with pop-fe)")
    ap.add_argument("--only", help="comma-separated station names, or 'xmb'")
    args = ap.parse_args()
    CACHE.mkdir(parents=True, exist_ok=True)
    out = ROOT / "data" / "music"
    out.mkdir(parents=True, exist_ok=True)
    only = set(s.strip().lower() for s in args.only.split(",")) if args.only else None
    for i, (name, fn) in enumerate(STATIONS):
        if only and name.lower() not in only:
            continue
        print("rendering", name)
        wav = CACHE / f"{name}.wav"
        write_wav(wav, fn())
        mp3 = out / f"{i + 1:02d} {name}.mp3"
        subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", str(wav), "-codec:a", "libmp3lame",
                        "-b:a", "128k", "-ar", str(SR), "-write_xing", "0", "-id3v2_version", "0", str(mp3)], check=True)
        print("  ", mp3.name, round(mp3.stat().st_size / 1e6, 2), "MB")
    if not only or "xmb" in only:
        print("rendering the XMB loop")
        wav = CACHE / "snd0.wav"
        write_wav(wav, xmb_theme())
        if args.atracdenc:
            oma = CACHE / "snd0.oma"
            at3 = ROOT / "assets" / "SND0.AT3"
            subprocess.run([args.atracdenc, "-e", "atrac3", "-i", str(wav), "-o", str(oma)], check=True,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            rate, block, js, ns = oma_to_at3(oma, at3)
            print(f"  SND0.AT3 {at3.stat().st_size} bytes, ATRAC3 {rate} Hz, {block}-byte frames, "
                  f"{ns / rate:.1f} s")
        else:
            print("  (no --atracdenc: wrote only", wav, ")")


if __name__ == "__main__":
    main()
