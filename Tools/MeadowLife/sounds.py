"""Small wings leaving in a hurry. Writes build/MeadowLife/Flutter1.wav to Flutter3.wav, mono, 44.1 kHz.

Each wingbeat is a puff of air: feathers slap on the way down and hiss on the way up. A flock is a few
birds a moment apart, each beating at its own rate and easing off as it gets away.
Uses NumPy, which Blender brings along: blender -b --python-exit-code 1 -P Tools/MeadowLife/sounds.py
"""

import wave
from pathlib import Path

import numpy as np

RATE = 44100
root = Path(__file__).resolve().parents[2]


def band(x, low, high):
    """Shapes noise to a band with soft shoulders."""
    f = np.fft.rfftfreq(len(x), 1 / RATE) + 1e-3
    return np.fft.irfft(np.fft.rfft(x) / np.sqrt(1 + (low / f) ** 4) / np.sqrt(1 + (f / high) ** 4), len(x))


def bird(rng, seconds=0.95):
    out = np.zeros(int(RATE * (seconds + 0.2)))
    t, beat = 0.0, 0
    rate = rng.uniform(17, 21)
    while t < seconds:
        gone = t / seconds
        n = int(RATE * rng.uniform(0.030, 0.038))
        e = np.sin(np.linspace(0, np.pi, n)) ** 1.6 * np.exp(-np.linspace(0, 1.4, n))
        slap = band(rng.standard_normal(n * 4), 380 * rng.uniform(0.9, 1.1), 2400 - 900 * gone)[n:2 * n] * e
        hiss = band(rng.standard_normal(n * 4), 2600, 7000 - 2500 * gone)[n:2 * n] * e * 0.35
        loud = (1 - gone) ** 1.5 * (1.25 if beat < 3 else 1) * rng.uniform(0.8, 1.1)
        at = int(t * RATE)
        out[at:at + n] += slap / (np.abs(slap).max() + 1e-9) * loud
        late = at + int(RATE * 0.5 / rate)
        out[late:late + n] += hiss / (np.abs(hiss).max() + 1e-9) * loud * 0.3
        t += rng.uniform(0.94, 1.06) / (rate * (1 - 0.18 * gone))
        beat += 1
    return out


for take, birds in enumerate((4, 5, 3), 1):
    rng = np.random.default_rng(300 + take)
    mix = np.zeros(int(RATE * 1.7))
    for i in range(birds):
        one = bird(rng, rng.uniform(0.8, 1.05)) * rng.uniform(0.55, 1)
        at = int(RATE * (0.0 if i == 0 else rng.uniform(0.04, 0.42)))
        mix[at:at + len(one)] += one
    mix = np.tanh(mix / np.abs(mix).max() * 1.3)
    mix *= 0.7 / np.abs(mix).max()
    mix[-2000:] *= np.linspace(1, 0, 2000)
    (root / "build" / "MeadowLife").mkdir(parents=True, exist_ok=True)
    with wave.open(str(root / "build" / "MeadowLife" / f"Flutter{take}.wav"), "wb") as f:
        f.setparams((1, 2, RATE, 0, "NONE", ""))
        f.writeframes((mix * 32767).astype("<i2").tobytes())
