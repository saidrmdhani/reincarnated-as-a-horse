"""Edit CC0 field recordings. Run with uv run --with scipy python Tools/Weather/sounds.py."""
import json
import ride_audio
import subprocess
from functools import lru_cache
from pathlib import Path

import numpy as np
from scipy.io import wavfile
from scipy.signal import butter, resample_poly, sosfilt

ROOT = Path(__file__).resolve().parents[2]
CACHE = ROOT / 'build/field'
OUT = ROOT / 'build/Weather/Sounds'
VOICE = ROOT / 'Content/Features/Neigh'
RATE = 44100
SOURCES = json.loads(Path(__file__).with_name('recordings.json').read_text())


@lru_cache(maxsize=2)
def recording(key):
    path = CACHE / (key.replace(':', '-') + '.mp3')
    if not path.exists():
        temp = path.with_suffix('.part')
        subprocess.run(['curl', '-fsSL', '--retry', '3', SOURCES[key][0], '-o', temp], check=True)
        temp.replace(path)
    raw = subprocess.check_output(['ffmpeg', '-v', 'error', '-i', path, '-ac', '1',
                                   '-ar', str(RATE), '-f', 'f32le', '-'])
    return np.frombuffer(raw, np.float32)


def cut(key, start, length, low=70, high=11500):
    first, n = round(start*RATE), round(length*RATE)
    x = recording(key)[first:first+n]
    if len(x) != n:
        raise ValueError(f'Short recording: {key}')
    return sosfilt(butter(2, [low, high], 'bandpass', fs=RATE, output='sos'), x)


def fade(x, attack, release):
    for part, seconds in [(x, attack), (x[::-1], release)]:
        n = round(seconds*RATE)
        part[:n] *= np.sin(np.linspace(0, np.pi/2, n))**2
    return x


def level(x, peak):
    return x * (peak / np.max(np.abs(x)))


def save(name, x, peak):
    wavfile.write(OUT / (name+'.wav'), RATE, np.rint(level(x, peak)*32767).astype('<i2'))


def hoofbeats():
    # Seconds at the main strike. Retain the attack and fade before the next step.
    for surface, key, hits in [
        ('Grass', 'horse_breath:11', [3.44, 4.42, 5.46]),
        ('Trail', 'horse_walking:5', [3.45, 3.97, 4.44]),
        ('Stone', 'horse_walking:1', [18.03, 18.68, 19.59]),
        ('Wood', 'horse_walking:2', [5.88, 6.18, 6.54]),
        ('Water', 'horse_water:5', [11.95, 12.33, 12.60]),
        ('Snow', 'horse_breath:11', [4.77, 5.80, 6.17]),
    ]:
        for i, hit in enumerate(hits):
            x = cut(key, hit-.036, .215, 65, 8400)
            if surface == 'Snow':
                crunch = cut('snow:0', [7.45, 8.32, 8.99][i], .215)
                x = level(x, .65) + level(crunch, .85)
            save(f'Hoof_{surface}_{i}', ride_audio.impact(surface, i, fade(x, .006, .098)), .40 if surface not in ('Stone','Snow') else .44)


def ambience():
    for name, key, start, seconds in [('Wind', 'wind_trees:2', 12, 29),
                                      ('Rain', 'rain:0', 31, 23),
                                      ('Creek', 'creek:4', 9, 19)]:
        x = cut(key, start, seconds+2)
        a = np.linspace(0, np.pi/2, RATE*2)
        x[:len(a)] = x[:len(a)]*np.sin(a) + x[-len(a):]*np.cos(a)
        if name == 'Wind':
            ride_audio.forest(x[:-len(a)], save)
        else:
            save(name, x[:-len(a)], .2)
    save('Thunder', fade(cut('rolling_thunder:0', 20.72, 10, 32), .14, 2.4), .62)


def calls():
    for name, key, start, length in [
        ('SnortA', 'horse_snort:0', 0, .55), ('SnortB', 'horse_snort:1', 0, .57),
        ('WhinnyA', 'horse_neigh:5', 10.68, 2.12), ('WhinnyB', 'horse_neigh:2', .36, 2.75),
        ('Breath', 'horse_breath:4', 6.28, 3.15),
    ]:
        x = fade(cut(key, start, length, 95, 9300), .018, .09)
        pcm = np.rint(level(resample_poly(x, 1, 2), .89)*32767).astype('<i2')
        pcm[0] = pcm[-1] = 0
        pcm.tofile(VOICE / (name+'.pcm'))


if __name__ == '__main__':
    for folder in (CACHE, OUT, VOICE):
        folder.mkdir(parents=True, exist_ok=True)
    hoofbeats()
    ambience()
    for i, start in enumerate((7.30, 8.0)):
        save('Blow'+str(i), fade(cut('horse_breath:4', start, .43, 95, 5600), .025, .12), .36)
    save('Recover', fade(cut('horse_snort:0', 0, .55, 95, 8500), .018, .09), .44)
    calls()
