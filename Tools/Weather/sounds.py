"""Synthesize the Weather slice's sounds as 16-bit mono WAV files in build/Weather/Sounds.

python3 Tools/Weather/sounds.py

Everything is generated from filtered noise and tuned resonators, seeded, so the set rebuilds
identically. Hoofbeats: three takes for each surface. Beds: seamless loops of wind, rain and creek,
and one roll of thunder.
"""

import math
import random
import struct
import wave
import zlib
from pathlib import Path

RATE = 44100
OUT = Path(__file__).resolve().parents[2] / "build" / "Weather" / "Sounds"
OUT.mkdir(parents=True, exist_ok=True)


def save(name, samples, peak=0.5):
    top = max(1e-6, max(abs(s) for s in samples))
    gain = peak / top
    with wave.open(str(OUT / (name + ".wav")), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(b"".join(struct.pack("<h", int(max(-1, min(1, s * gain)) * 32767)) for s in samples))


class Filter:
    """Chamberlin state-variable filter."""

    def __init__(self, cutoff, q=0.7):
        self.low = self.band = 0.0
        self.set(cutoff, q)

    def set(self, cutoff, q=None):
        self.f = 2 * math.sin(math.pi * min(cutoff, RATE / 6) / RATE)
        if q is not None:
            self.q = 1 / q

    def __call__(self, x):
        self.low += self.f * self.band
        high = x - self.low - self.q * self.band
        self.band += self.f * high
        return self.low, self.band, high


def env(t, attack, decay):
    return (t / attack if t < attack else math.exp(-(t - attack) / decay))


def resonator(freqs, n, rnd):
    """Struck modes: (frequency, decay seconds, gain)."""
    out = [0.0] * n
    for f, d, g in freqs:
        f *= rnd.uniform(0.96, 1.04)
        ph = rnd.random() * 6.28
        for i in range(n):
            t = i / RATE
            out[i] += g * math.sin(2 * math.pi * f * t + ph) * math.exp(-t / d)
    return out


def hoof(surface, take):
    rnd = random.Random(zlib.crc32(("%s%d" % (surface, take)).encode()))
    n = int(RATE * 0.45)
    out = [0.0] * n
    # The weight of the horse: a short low thump that falls in pitch.
    body = {"grass": 0.6, "trail": 0.9, "wood": 0.7, "stone": 0.8, "water": 0.35, "snow": 0.45}[surface]
    f0 = rnd.uniform(95, 125)
    ph = 0
    for i in range(int(RATE * 0.12)):
        t = i / RATE
        ph += 2 * math.pi * f0 * (1 - 0.45 * min(1, t / 0.06)) / RATE
        out[i] += body * math.sin(ph) * env(t, 0.002, 0.03)
    lp = Filter(rnd.uniform(700, 1100))
    bp = Filter(3000, 1.2)
    if surface in ("grass", "trail"):
        # Soft ground: a muffled scuff; the trail adds grit and small stones.
        grit = surface == "trail"
        for i in range(int(RATE * 0.16)):
            t = i / RATE
            x = rnd.uniform(-1, 1)
            low, _, _ = lp(x)
            out[i] += low * 0.8 * env(t, 0.003, 0.035 if grit else 0.05)
            if grit:
                _, band, _ = bp(x)
                out[i] += band * 0.35 * env(t, 0.004, 0.05) * (1 if rnd.random() > 0.3 else 0.2)
    elif surface == "wood":
        # Hollow boards: a click and three plank modes that ring a little.
        modes = resonator([(rnd.uniform(170, 200), 0.11, 0.9), (rnd.uniform(390, 450), 0.07, 0.6),
                           (rnd.uniform(720, 820), 0.045, 0.4), (1650, 0.02, 0.25)], int(RATE * 0.35), rnd)
        for i, m in enumerate(modes):
            out[i] += m * 0.8
        for i in range(int(RATE * 0.01)):
            out[i] += rnd.uniform(-1, 1) * 0.7 * (1 - i / (RATE * 0.01))
    elif surface == "stone":
        modes = resonator([(rnd.uniform(1700, 2100), 0.03, 0.7), (rnd.uniform(3100, 3600), 0.018, 0.5),
                           (rnd.uniform(5200, 6000), 0.01, 0.3)], int(RATE * 0.15), rnd)
        for i, m in enumerate(modes):
            out[i] += m * 0.6
    elif surface == "water":
        # Sharp splash, then bubbles rising in pitch.
        hp = Filter(1500, 0.8)
        for i in range(int(RATE * 0.3)):
            t = i / RATE
            _, band, high = hp(rnd.uniform(-1, 1))
            out[i] += (band * 0.6 + high * 0.4) * env(t, 0.004, 0.07)
        for _ in range(rnd.randint(4, 8)):
            start = int(RATE * rnd.uniform(0.02, 0.2))
            f = rnd.uniform(500, 1300)
            d = rnd.uniform(0.02, 0.05)
            ph = 0
            for i in range(int(RATE * d * 4)):
                t = i / RATE
                ph += 2 * math.pi * f * (1 + t * 9) / RATE
                if start + i < n:
                    out[start + i] += 0.35 * math.sin(ph) * math.exp(-t / d)
    elif surface == "snow":
        # Packing snow: a muffled crunch of many tiny grains.
        lp2 = Filter(2200, 0.6)
        for i in range(int(RATE * 0.18)):
            t = i / RATE
            grain = rnd.uniform(-1, 1) if rnd.random() < 0.18 else 0
            low, _, _ = lp2(grain)
            out[i] += low * 2.2 * env(t, 0.01, 0.07)
    return out


def loop(name, seconds, make, peak):
    n = int(RATE * seconds)
    fade = int(RATE * 1.0)
    data = make(n + fade)
    # Crossfade the tail into the head so the loop has no seam.
    for i in range(fade):
        a = i / fade
        data[i] = data[i] * a + data[n + i] * (1 - a)
    save(name, data[:n], peak)


def wind(n):
    rnd = random.Random(7)
    f = Filter(300, 1.5)
    out, brown = [], 0.0
    for i in range(n):
        t = i / RATE
        brown = brown * 0.995 + rnd.uniform(-1, 1) * 0.1
        gust = 0.55 + 0.45 * math.sin(t * 0.7) * math.sin(t * 0.23 + 1) + 0.15 * math.sin(t * 1.9)
        f.set(220 + 380 * gust, 2.0)
        _, band, _ = f(brown)
        out.append(band * (0.3 + 0.7 * gust))
    return out


def rain(n):
    rnd = random.Random(11)
    hp = Filter(900, 0.7)
    lp = Filter(6000, 0.7)
    b = [0.0] * 3
    out = []
    drops = []
    for i in range(n):
        # Pink-ish noise for the hiss of distant rain.
        w = rnd.uniform(-1, 1)
        b[0] = 0.99765 * b[0] + w * 0.099
        b[1] = 0.963 * b[1] + w * 0.2965
        b[2] = 0.57 * b[2] + w * 1.0527
        _, _, high = hp(b[0] + b[1] + b[2] + w * 0.18)
        low, _, _ = lp(high)
        s = low * 0.25
        if rnd.random() < 260 / RATE:
            drops.append([rnd.uniform(2500, 6000), 0.0, rnd.uniform(0.2, 0.7)])
        for d in drops:
            s += d[2] * math.sin(2 * math.pi * d[0] * d[1]) * math.exp(-d[1] / 0.004)
            d[1] += 1 / RATE
        drops = [d for d in drops if d[1] < 0.03]
        out.append(s)
    return out


def creek(n):
    rnd = random.Random(23)
    f = Filter(500, 1.2)
    out, bubbles = [], []
    for i in range(n):
        t = i / RATE
        f.set(380 + 160 * math.sin(t * 1.3) + 90 * math.sin(t * 3.1), 1.4)
        _, band, _ = f(rnd.uniform(-1, 1))
        s = band * 0.35
        if rnd.random() < 55 / RATE:
            bubbles.append([rnd.uniform(350, 1100), 0.0, rnd.uniform(0.015, 0.05), 0.0, rnd.uniform(0.1, 0.35)])
        for b in bubbles:
            b[3] += 2 * math.pi * b[0] * (1 + b[1] * 12) / RATE
            s += b[4] * math.sin(b[3]) * math.exp(-b[1] / b[2])
            b[1] += 1 / RATE
        bubbles = [b for b in bubbles if b[1] < b[2] * 5]
        out.append(s)
    return out


def thunder():
    rnd = random.Random(31)
    n = int(RATE * 6)
    lp = Filter(140, 0.8)
    crack = Filter(1800, 0.7)
    out, brown = [], 0.0
    for i in range(n):
        t = i / RATE
        brown = brown * 0.997 + rnd.uniform(-1, 1) * 0.08
        low, _, _ = lp(brown)
        rumble = low * (1 - math.exp(-t / 0.15)) * math.exp(-t / 1.9) * (0.8 + 0.4 * math.sin(t * 3.3) * math.sin(t * 1.1))
        _, band, _ = crack(rnd.uniform(-1, 1))
        out.append(rumble * 3 + band * 0.25 * math.exp(-t / 0.12))
    save("Thunder", out, 0.7)


for surface in ["grass", "trail", "wood", "stone", "water", "snow"]:
    for take in range(3):
        save("Hoof_%s_%d" % (surface.capitalize(), take), hoof(surface, take), 0.6)
loop("Wind", 12, wind, 0.45)
loop("Rain", 8, rain, 0.45)
loop("Creek", 10, creek, 0.45)
thunder()
print("SOUNDS", sorted(p.name for p in OUT.iterdir()))
