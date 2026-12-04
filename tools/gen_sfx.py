#!/usr/bin/env python3
"""gen_sfx.py - Cover Flow PSP's UI sound styles, synthesized (from Cover Flow Pro's
gen_sfx_styles.py, plus an XMB-style set and an 8-bit Arcade set for the PSP).

Writes data/sounds/<style>.snd for the PSP: "CFSN", u16 count, u16 rate, count x u32
sample counts, then 16-bit mono samples. --wav DIR also writes each sound as a WAV.

Original Cover Flow Pro notes:

Four sets of the six UI sounds (sound.h SoundId order: move, tab, open,
close, change, confirm), all original:

  Alien     a spaceship's computer: bloops, warps, whole-tone arpeggios
  Imperial  a battle station: servos, hydraulics, heavy doors, a low minor
            power-up
  Code      digital rain: bit-crushed chirps, data bursts, an "access
            granted" chime
  Aero      glass and water: tinks, drops, bubbly chimes (Frutiger Aero)

(The XMB style isn't made here: Cover Flow Pro reads the console's own XMB
sounds from its system files at start-up: sound_load_xmb, sound.c.)

Writes src/core/sfx_styles_data.c (48 kHz mono 16-bit) and, with --wav DIR,
each sound as a WAV to listen to. Needs numpy.
"""
import os
import sys
import struct
import wave
import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SR = 44100
NAMES = ["move", "tab", "open", "close", "change", "confirm"]
rng = np.random.default_rng(20261202)


def t_of(dur):
    return np.arange(int(dur * SR)) / SR


def osc(freq, dur, shape="sine"):
    """freq: number or array (Hz) -> waveform"""
    n = int(dur * SR)
    f = np.broadcast_to(np.asarray(freq, dtype=np.float64), (n,)) if np.ndim(freq) == 0 else np.asarray(freq, dtype=np.float64)[:n]
    if len(f) < n:
        f = np.concatenate([f, np.full(n - len(f), f[-1])])
    ph = np.cumsum(f) / SR
    if shape == "sine":
        return np.sin(2 * np.pi * ph)
    if shape == "square":
        return np.sign(np.sin(2 * np.pi * ph))
    if shape == "tri":
        return 2 * np.abs(2 * (ph - np.floor(ph + 0.5))) - 1
    if shape == "saw":
        return 2 * (ph - np.floor(ph + 0.5))
    raise ValueError(shape)


def env(dur, att=0.002, tau=0.05, hold=0.0):
    t = t_of(dur)
    e = np.where(t < att, t / max(att, 1e-6), np.exp(-np.maximum(t - att - hold, 0) / tau))
    return e


def glide(f0, f1, dur, curve="exp"):
    t = t_of(dur) / dur
    if curve == "exp":
        return f0 * (f1 / f0) ** t
    return f0 + (f1 - f0) * t


def onepole_lp(x, fc):
    a = 1 - np.exp(-2 * np.pi * fc / SR)
    y = np.empty_like(x)
    s = 0.0
    for i, v in enumerate(x):
        s += a * (v - s)
        y[i] = s
    return y


def lp(x, fc, order=2):
    for _ in range(order):
        x = onepole_lp(x, fc)
    return x


def hp(x, fc):
    return x - onepole_lp(x, fc)


def bandpass(x, fc, q=4.0):
    """state-variable band-pass, fc may be an array"""
    n = len(x)
    fcs = np.broadcast_to(np.asarray(fc, dtype=np.float64), (n,)) if np.ndim(fc) == 0 else np.asarray(fc)
    f = 2 * np.sin(np.pi * np.minimum(fcs, SR / 6) / SR)
    low = band = 0.0
    y = np.empty(n)
    for i in range(n):
        low += f[i] * band
        high = x[i] - low - band / q
        band += f[i] * high
        y[i] = band
    return y


def noise(dur):
    return rng.uniform(-1, 1, int(dur * SR))


def fm(fc, ratio, index, dur, idx_tau=0.1):
    t = t_of(dur)
    ix = index * np.exp(-t / idx_tau)
    return np.sin(2 * np.pi * fc * t + ix * np.sin(2 * np.pi * fc * ratio * t))


def bell(f, dur, tau=0.4, partials=((1, 1.0), (2.76, 0.35), (5.4, 0.15), (8.93, 0.06))):
    t = t_of(dur)
    y = np.zeros_like(t)
    for r, a in partials:
        y += a * np.sin(2 * np.pi * f * r * t) * np.exp(-t * r ** 0.5 / tau)
    return y * np.minimum(t / 0.002, 1)


def crush(x, bits=4, hold=4):
    q = 2 ** (bits - 1)
    y = np.round(x * q) / q
    if hold > 1:
        y = np.repeat(y[::hold], hold)[:len(x)]
    return y


def place(total, parts):
    """parts: list of (start seconds, array) -> mixed array of total seconds"""
    out = np.zeros(int(total * SR))
    for st, a in parts:
        i = int(st * SR)
        n = min(len(a), len(out) - i)
        if n > 0:
            out[i:i + n] += a[:n]
    return out


def reverb(x, tail=0.6, mix=0.25, seed=1):
    """a soft tail: convolution with decaying noise"""
    r = np.random.default_rng(seed)
    n = int(tail * SR)
    ir = r.standard_normal(n) * np.exp(-np.arange(n) / (tail * SR / 6.0))
    ir = lp(ir, 5000, 1)
    ir /= np.sqrt(np.sum(ir ** 2))
    wet = np.convolve(x, ir)
    y = np.concatenate([x, np.zeros(len(wet) - len(x))])
    return y * (1 - mix * 0.3) + wet * mix


def fade_tail(x, ms=8):
    n = min(len(x), int(ms / 1000 * SR))
    if n > 1:
        x = x.copy()
        x[-n:] *= np.linspace(1, 0, n)
    return x


def trim(x, rel=0.003):
    """cut the tail where it has faded to -50 dB of the peak"""
    floor = np.max(np.abs(x)) * rel if len(x) else 0.0
    idx = np.nonzero(np.abs(x) > floor)[0]
    if len(idx) == 0:
        return x[:1]
    return fade_tail(x[:idx[-1] + 1])


def mtof(m):
    return 440.0 * 2 ** ((m - 69) / 12.0)


# ---------------------------------------------------------------- Alien
def alien():
    s = {}
    d = 0.06
    s["move"] = osc(glide(1500, 880, d), d) * env(d, 0.002, 0.018) * 0.9 + osc(glide(3000, 1760, d), d) * env(d, 0.002, 0.01) * 0.15
    d = 0.12
    a = osc(glide(1100, 1100, d), d) * env(d, 0.001, 0.015)
    b = osc(glide(1650, 1650, d), d) * env(d, 0.001, 0.02)
    s["change"] = place(0.12, [(0, a * 0.8), (0.045, b * 0.7)])
    d = 0.32
    sw = glide(350, 2600, d)
    nz = bandpass(noise(d), sw, 6) * 1.6
    th = osc(glide(300, 950, d), d) * (0.6 + 0.4 * np.sin(2 * np.pi * 28 * t_of(d)))
    s["tab"] = (nz * 0.6 + th * 0.4) * env(d, 0.02, 0.08, 0.08)
    notes = [76, 78, 80, 82, 86]   # whole-tone run
    parts = [(i * 0.055, fm(mtof(m), 1.41, 1.2, 0.5, 0.08) * env(0.5, 0.002, 0.16) * (0.75 + 0.06 * i)) for i, m in enumerate(notes)]
    s["open"] = reverb(place(0.75, parts), 0.6, 0.35)
    notes = [84, 80, 76]
    parts = [(i * 0.06, fm(mtof(m), 1.41, 1.0, 0.45, 0.08) * env(0.45, 0.002, 0.13) * 0.8) for i, m in enumerate(notes)]
    parts.append((0.10, osc(glide(420, 140, 0.35), 0.35) * env(0.35, 0.01, 0.12) * 0.5))
    s["close"] = reverb(place(0.7, parts), 0.5, 0.3)
    d = 0.9
    t = t_of(d)
    vib = 1 + (0.02 + 0.06 * t / d) * np.sin(2 * np.pi * (6 + 8 * t / d) * t)
    sweep = osc(glide(220, 1800, d) * vib, d) * np.minimum(t / 0.25, 1) * np.exp(-np.maximum(t - 0.45, 0) / 0.15)
    shimmer = sum(osc(mtof(m), d) * env(d, 0.25, 0.2, 0.2) * 0.12 for m in (91, 95, 98))
    s["confirm"] = reverb(sweep * 0.55 + shimmer, 0.8, 0.35)
    return s


# ---------------------------------------------------------------- Imperial
def imperial():
    s = {}
    d = 0.07
    click = bandpass(noise(d), 2400, 3) * env(d, 0.0005, 0.006) * 1.6
    thump = osc(glide(140, 70, d), d) * env(d, 0.001, 0.02)
    s["move"] = click * 0.5 + thump * 0.8
    d = 0.11
    beep = lp(osc(880, d, "square"), 2500) * env(d, 0.002, 0.05, 0.03) * 0.5 + osc(440, d, "square") * env(d, 0.002, 0.04) * 0.15
    s["change"] = lp(beep, 3500, 1)
    d = 0.32
    hiss = hp(noise(d), 1800) * env(d, 0.004, 0.07) * 0.8
    clunk = osc(glide(95, 55, 0.12), 0.12) * env(0.12, 0.001, 0.04)
    s["tab"] = place(0.32, [(0, hiss * 0.7), (0.0, clunk * 0.9)])
    d = 0.75
    t = t_of(d)
    hum = lp(osc(glide(62, 108, d), d, "saw"), 600) * np.minimum(t / 0.35, 1) * np.exp(-np.maximum(t - 0.5, 0) / 0.1)
    air = hp(noise(d), 1200) * np.minimum(t / 0.5, 1) * np.exp(-np.maximum(t - 0.55, 0) / 0.06) * 0.35
    ring = sum(osc(f, d) * env(d, 0.2, 0.25, 0.2) * a for f, a in ((331, 0.08), (512, 0.05), (791, 0.03)))
    s["open"] = reverb(hum * 0.9 + air + ring, 0.6, 0.25)
    d = 0.6
    hiss = hp(noise(0.25), 1500) * env(0.25, 0.01, 0.06) * 0.5
    slam = osc(glide(110, 45, 0.25), 0.25) * env(0.25, 0.0008, 0.07) * 1.1
    metal = sum(osc(f, 0.5) * env(0.5, 0.001, 0.12) * a for f, a in ((330, 0.18), (512, 0.12), (791, 0.08), (1220, 0.05)))
    s["close"] = reverb(place(d, [(0, hiss), (0.1, slam), (0.1, metal)]), 0.6, 0.3)
    d = 1.1
    t = t_of(d)
    chord = sum(osc(mtof(m), d, "saw") * a for m, a in ((33, 0.5), (40, 0.4), (48, 0.3), (52, 0.2)))   # A1 E2 C3 E3: minor
    cut = 200 + 1600 * np.minimum(t / 0.7, 1) ** 2
    swell = bandpass(chord, cut, 1.2) * np.minimum(t / 0.5, 1) * np.exp(-np.maximum(t - 0.7, 0) / 0.15)
    sub = osc(55, d) * np.minimum(t / 0.3, 1) * np.exp(-np.maximum(t - 0.7, 0) / 0.15) * 0.6
    s["confirm"] = reverb(swell * 1.2 + sub, 0.9, 0.3)
    return s


# ---------------------------------------------------------------- Code
def code():
    s = {}
    d = 0.035
    s["move"] = crush(osc(2400, d, "square") * env(d, 0.0005, 0.008), 3, 3) * 0.5
    d = 0.06
    k1 = hp(noise(0.012), 2500) * env(0.012, 0.0003, 0.003)
    sq = crush(osc(1800, 0.03, "square") * env(0.03, 0.0005, 0.01), 3, 2) * 0.35
    s["change"] = place(d, [(0, k1 * 0.8), (0.018, k1 * 0.6), (0.005, sq)])
    pitches = [1760, 2637, 1318, 3520, 2093, 1568, 2794, 2349]
    parts = [(i * 0.016, crush(osc(f, 0.014, "square") * env(0.014, 0.0005, 0.006), 3, 4) * 0.45) for i, f in enumerate(pitches)]
    s["tab"] = place(0.16, parts)
    parts = []
    for i in range(14):
        f = 600 * 2 ** (i / 5.0 + rng.uniform(-0.3, 0.3))
        parts.append((i * 0.022, crush(osc(f, 0.02, "square") * env(0.02, 0.0005, 0.008), 3, 3) * 0.4))
    parts.append((0.31, osc(mtof(88), 0.3) * env(0.3, 0.002, 0.08) * 0.35))
    s["open"] = reverb(place(0.62, parts), 0.4, 0.2)
    parts = []
    for i in range(9):
        f = 3000 * 2 ** (-i / 3.5 + rng.uniform(-0.2, 0.2))
        parts.append((i * 0.025, crush(osc(f, 0.022, "square") * env(0.022, 0.0005, 0.01), 3, 2 + i) * 0.4))
    s["close"] = place(0.3, parts)
    d = 0.9
    a = crush(osc(mtof(88), 0.18, "square") * env(0.18, 0.002, 0.07), 4, 2) * 0.35
    b = crush(osc(mtof(95), 0.35, "square") * env(0.35, 0.002, 0.12), 4, 2) * 0.35
    base = osc(110, 0.6) * env(0.6, 0.01, 0.2) * 0.35
    s["confirm"] = reverb(lp(place(d, [(0, a), (0.13, b), (0, base)]), 6000, 1), 0.5, 0.25)
    return s


# ---------------------------------------------------------------- Aero
def aero():
    s = {}
    d = 0.09
    s["move"] = bell(2093, d, 0.05, ((1, 1.0), (2.76, 0.2))) * 0.6
    d = 0.09
    s["change"] = osc(glide(750, 1600, 0.03, "exp").tolist() + [1600] * (int(d * SR) - int(0.03 * SR)), d) * env(d, 0.001, 0.03) * 0.7
    d = 0.3
    drop1 = osc(glide(900, 1900, 0.04).tolist() + [1900] * int(0.04 * SR), 0.08) * env(0.08, 0.001, 0.025)
    drop2 = osc(glide(1250, 2600, 0.035).tolist() + [2600] * int(0.045 * SR), 0.08) * env(0.08, 0.001, 0.025)
    air = bandpass(noise(0.22), glide(1500, 5000, 0.22), 2) * env(0.22, 0.03, 0.05) * 0.25
    s["tab"] = reverb(place(d, [(0, drop1 * 0.6), (0.055, drop2 * 0.5), (0, air)]), 0.4, 0.25)
    notes = [84, 88, 91, 95, 98]       # Cmaj9
    parts = [(i * 0.04, bell(mtof(m), 1.0, 0.35) * (0.5 - 0.03 * i)) for i, m in enumerate(notes)]
    s["open"] = reverb(place(1.0, parts), 0.9, 0.4)
    parts = [(0, bell(mtof(91), 0.8, 0.3) * 0.5), (0.09, bell(mtof(84), 0.8, 0.35) * 0.5)]
    s["close"] = reverb(place(0.8, parts), 0.7, 0.35)
    notes = [76, 83, 88, 92, 95, 100]  # Emaj9 up
    parts = [(i * 0.03, bell(mtof(m), 1.3, 0.45) * 0.4) for i, m in enumerate(notes)]
    d = 1.3
    t = t_of(d)
    glints = sum(osc(mtof(m), d) * np.exp(-((t - 0.25 - 0.05 * i) / 0.06) ** 2) * 0.12 for i, m in enumerate((103, 107, 110)))
    s["confirm"] = reverb(place(d, parts) + glints, 1.0, 0.45)
    return s


# ---------------------------------------------------------------- XMB (a recreation)
def xmb():
    """In the spirit of the PSP's menu sounds: a soft glassy tick for the cursor, a bright
    two-note 'decide', a low 'back', an airy whoosh between tabs. Made here, not copied."""
    s = {}
    d = 0.05
    tick = osc(2350, d) * env(d, 0.0004, 0.006) * 0.8 + osc(1175, d) * env(d, 0.0006, 0.012) * 0.5
    click = hp(noise(0.01), 4000) * env(0.01, 0.0002, 0.0015) * 0.5
    s["move"] = place(d, [(0, tick), (0, click)])
    d = 0.07
    s["change"] = place(d, [(0, osc(1760, d) * env(d, 0.0005, 0.01) * 0.8 + osc(3520, d) * env(d, 0.0005, 0.005) * 0.25)])
    d = 0.36
    air = bandpass(noise(d), glide(700, 3800, d), 1.6) * env(d, 0.05, 0.07, 0.05) * 0.9
    s["tab"] = reverb(place(d, [(0, air), (0.06, bell(1568, 0.25, 0.05, ((1, 1.0), (2.0, 0.3))) * 0.3)]), 0.4, 0.2)
    parts = [(0, bell(mtof(84), 0.6, 0.16, ((1, 1.0), (2.0, 0.4), (3.0, 0.12))) * 0.55),
             (0.07, bell(mtof(91), 0.8, 0.22, ((1, 1.0), (2.0, 0.4), (3.0, 0.12))) * 0.55)]
    s["open"] = reverb(place(0.9, parts), 0.6, 0.3)
    parts = [(0, bell(mtof(79), 0.5, 0.12, ((1, 1.0), (2.0, 0.3))) * 0.5),
             (0.07, bell(mtof(72), 0.6, 0.16, ((1, 1.0), (2.0, 0.3))) * 0.5)]
    s["close"] = reverb(place(0.7, parts), 0.5, 0.25)
    d = 1.6
    t = t_of(d)
    swell = bandpass(noise(d), glide(300, 6000, d), 1.2) * np.minimum(t / 0.6, 1) * np.exp(-np.maximum(t - 0.6, 0) / 0.25) * 0.5
    chord = [(0.05 + 0.06 * i, bell(mtof(m), 1.4, 0.5, ((1, 1.0), (2.0, 0.35), (3.0, 0.1))) * 0.32)
             for i, m in enumerate((72, 79, 84, 88, 91))]
    s["confirm"] = reverb(place(d, chord) + swell, 1.1, 0.4)
    return s


# ---------------------------------------------------------------- Arcade (8-bit)
def pulse(freq, dur, duty=0.25):
    n = int(dur * SR)
    f = np.broadcast_to(np.asarray(freq, dtype=np.float64), (n,)) if np.ndim(freq) == 0 else np.asarray(freq, dtype=np.float64)[:n]
    if len(f) < n:
        f = np.concatenate([f, np.full(n - len(f), f[-1])])
    ph = np.cumsum(f) / SR
    return np.where((ph % 1.0) < duty, 1.0, -1.0)


def arcade():
    s = {}
    d = 0.045
    s["move"] = pulse(1318, d, 0.25) * env(d, 0.0005, 0.02) * 0.5
    d = 0.06
    s["change"] = crush(noise(d), 4, 6) * env(d, 0.0005, 0.012) * 0.6
    parts = [(0, pulse(880, 0.05, 0.5) * env(0.05, 0.0005, 0.03) * 0.5),
             (0.05, pulse(1318, 0.08, 0.5) * env(0.08, 0.0005, 0.05) * 0.5)]
    s["tab"] = place(0.14, parts)
    notes = [72, 76, 79, 84]
    s["open"] = place(0.36, [(i * 0.06, pulse(mtof(m), 0.09, 0.25) * env(0.09, 0.0005, 0.06) * 0.45) for i, m in enumerate(notes)])
    notes = [84, 79, 76, 72]
    s["close"] = place(0.36, [(i * 0.06, pulse(mtof(m), 0.09, 0.25) * env(0.09, 0.0005, 0.06) * 0.45) for i, m in enumerate(notes)])
    d = 0.75
    t = t_of(d)
    sweep = pulse(glide(220, 1760, 0.45).tolist() + [1760] * (int(d * SR) - int(0.45 * SR)), d, 0.5)
    trem = 0.6 + 0.4 * np.sign(np.sin(2 * np.pi * 24 * t))
    coin = place(d, [(0.45, pulse(mtof(83), 0.08, 0.5) * 0.4), (0.53, pulse(mtof(88), 0.22, 0.5) * env(0.22, 0.001, 0.12) * 0.4)])
    s["confirm"] = sweep * trem * np.exp(-np.maximum(t - 0.35, 0) / 0.06) * 0.35 + coin
    return s


# per sound: the peak it's set to (the frequent ones softer)
PEAK = {"move": 0.22, "change": 0.24, "tab": 0.30, "open": 0.32, "close": 0.30, "confirm": 0.34}
STYLES = [("xmb", xmb), ("alien", alien), ("computer", code), ("aero", aero), ("imperial", imperial), ("arcade", arcade)]


def finish(x, name):
    x = trim(np.asarray(x, dtype=np.float64))
    pk = np.max(np.abs(x)) if len(x) else 1.0
    if pk > 0:
        x = x * (PEAK[name] / pk)
    return np.clip(np.round(x * 32767), -32768, 32767).astype(np.int16)


def main():
    wav_dir = None
    if "--wav" in sys.argv:
        wav_dir = sys.argv[sys.argv.index("--wav") + 1]
        os.makedirs(wav_dir, exist_ok=True)
    out_dir = os.path.join(ROOT, "data", "sounds")
    os.makedirs(out_dir, exist_ok=True)
    for sname, fn in STYLES:
        snd = fn()
        datas = [finish(snd[n], n) for n in NAMES]
        with open(os.path.join(out_dir, sname + ".snd"), "wb") as f:
            f.write(b"CFSN" + struct.pack("<HH", len(NAMES), SR))
            f.write(struct.pack("<%dI" % len(NAMES), *[len(d) for d in datas]))
            for d in datas:
                f.write(d.astype("<i2").tobytes())
        print("%-9s %s" % (sname, "  ".join("%s %.2fs" % (n, len(d) / SR) for n, d in zip(NAMES, datas))))
        if wav_dir:
            for n, d in zip(NAMES, datas):
                w = wave.open(os.path.join(wav_dir, "%s_%s.wav" % (sname, n)), "wb")
                w.setnchannels(1); w.setsampwidth(2); w.setframerate(SR)
                w.writeframes(d.astype("<i2").tobytes()); w.close()


if __name__ == "__main__":
    main()
