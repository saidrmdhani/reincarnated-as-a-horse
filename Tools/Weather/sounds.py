"""Rebuild the valley samples with uv run --with scipy Tools/Weather/sounds.py."""
from pathlib import Path
import zlib

import numpy as np
from scipy.io import wavfile
from scipy.signal import butter, sosfilt

RATE = 44100
OUT = Path(__file__).resolve().parents[2] / "build/Weather/Sounds"


def noise(rng, n, low, high):
    bands = butter(2, [low, high], btype="bandpass", fs=RATE, output="sos")
    x = sosfilt(bands, rng.standard_normal(n + 4096))[4096:]
    return x / x.std()


def scatter(rng, x, count, span, band, decay, gain):
    """Individual strikes of grains, blades, spray or drops on a resonant surface."""
    for _ in range(count):
        start = int(RATE * rng.uniform(*span))
        tail = rng.uniform(.5, 1.6) * decay
        part = x[start:start + int(7 * tail * RATE)]
        t = np.arange(len(part)) / RATE
        f = rng.uniform(*band)
        pulse = np.sin(2 * np.pi * f * t * (1 + .035 * t / tail))
        part += gain * rng.uniform(.15, 1) * pulse * np.exp(-t / tail)


# Weight, hoof wall resonance, scuff band, scuff decay, debris density.
GROUND = {
    "Grass": (.86, 410, (460, 3100), .044, 65),
    "Trail": (1., 560, (680, 3900), .029, 110),
    "Wood": (.88, 720, (280, 1950), .026, 9),
    "Stone": (.75, 980, (1100, 5400), .019, 22),
    "Water": (.58, 360, (550, 4900), .081, 290),
    "Snow": (.71, 290, (810, 2650), .061, 220),
}


def hoof(rng, surface):
    weight, cavity, band, decay, grains = GROUND[surface]
    t = np.arange(RATE // 2) / RATE
    x = np.zeros_like(t)
    hard = surface in ("Wood", "Stone")
    # Heel and toe close a few milliseconds apart. Short, noisy resonances
    # keep the hoof hollow without leaving a pitched note between strides.
    for start, force in [(0, .78), (rng.uniform(.009, .024), 1.)]:
        age = np.maximum(0, t - start)
        strike = force * (1 - np.exp(-age / .0009))
        x += strike * weight * noise(rng, len(t), 76, 215) * np.exp(-age / .026)
        f = cavity * rng.uniform(.83, 1.17)
        x += strike * (.88 if hard else .49) * noise(rng, len(t), f*.78, f*1.25) * np.exp(-age/.012)
        if hard:
            for mode, ring in ([(195, .058), (435, .035)] if surface == "Wood"
                               else [(1390, .011), (2670, .007)]):
                x += .68 * strike * np.sin(2*np.pi*mode*age*rng.uniform(.95, 1.05)) * np.exp(-age/ring)
    scuff = noise(rng, len(t), *band)
    x += (.54 if surface == "Water" else .27) * scuff * (1-np.exp(-t/.009)) * np.exp(-t/decay)
    scatter(rng, x, grains, (.004, decay*3), band, .0028, .19)
    if surface == "Water":
        scatter(rng, x, 42, (.03, .26), (360, 1500), .007, .28)
    return np.tanh(x * .59)


def bed(rng, name, seconds):
    # Generate an extra two seconds for a constant-power join.
    n = RATE * (seconds + 2)
    t = np.arange(n) / RATE
    def layer(low, high):
        return noise(rng, n, low, high)

    def drift(speed):
        return .5 + .5 * np.tanh(layer(speed, speed * 3))

    if name == "Wind":
        gust = drift(.11)
        x = .38 * layer(85, 290) + (.19 + .47*gust) * layer(220, 740)
        x += (.05 + .26*gust) * drift(.63) * layer(980, 4300)
    elif name == "Rain":
        x = .42*layer(220, 880) + .31*layer(840, 2900) + .16*layer(3200, 7700)
        scatter(rng, x, 135*seconds, (0, seconds+2), (630, 3550), .004, 1.65)
        scatter(rng, x, 18*seconds, (0, seconds+2), (240, 760), .009, 1.3)
    else:
        x = .34*layer(125, 485) + (.24+.23*drift(.41))*layer(510, 1800)
        x += (.11+.13*drift(.79))*layer(2000, 6200)
        scatter(rng, x, 115*seconds, (0, seconds+2), (390, 1950), .008, 1.55)
    fade = np.linspace(0, np.pi/2, 2*RATE)
    x[:len(fade)] = x[:len(fade)]*np.sin(fade) + x[-len(fade):]*np.cos(fade)
    return x[:-len(fade)]


def thunder(rng):
    t = np.arange(9*RATE) / RATE
    x = np.zeros_like(t)
    # A distant report followed by progressively darker returns off the ridges.
    for start, level, high, decay in [(0, 1, 1250, .11), (.07, .93, 340, .45),
                                      (.34, .75, 165, .88), (1.12, .48, 121, 1.4),
                                      (2.36, .33, 97, 1.6), (3.84, .15, 84, 1.35)]:
        age = np.maximum(0, t-start)
        x += level * noise(rng, len(t), 34, high) * (1-np.exp(-age/(.12*decay))) * np.exp(-age/decay)
    return x


def save(name, x, peak, loop=False):
    if not loop:
        x[-2205:] *= np.linspace(1, 0, 2205)
    pcm = np.rint(x * (32767 * peak / np.max(np.abs(x)))).astype(np.int16)
    wavfile.write(OUT / (name + ".wav"), RATE, pcm)


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    for surface in GROUND:
        for take in range(3):
            name = f"Hoof_{surface}_{take}"
            save(name, hoof(np.random.default_rng(zlib.crc32(name.encode())), surface), .39)
    for name, seconds, peak in [("Wind", 29, .19), ("Rain", 23, .23), ("Creek", 19, .21)]:
        save(name, bed(np.random.default_rng(seconds), name, seconds), peak, loop=True)
    save("Thunder", thunder(np.random.default_rng(31)), .59)
