"""Render individual cues from the Pine Ride study. Unreal supplies timing and placement."""
import numpy as np
from scipy.interpolate import PchipInterpolator
from scipy.signal import butter, fftconvolve, sosfiltfilt

RATE = 44100
SECONDS = 24
N = RATE * SECONDS
T = np.arange(N) / RATE
rng = np.random.default_rng(1907)
U = rng.uniform


def n(seconds):
    return max(1, round(seconds * RATE))


def norm(x):
    return x / max(np.max(np.abs(x)), 1e-9)


def env(length, attack, decay):
    t = np.arange(n(length)) / RATE
    e = np.minimum(t / attack, 1) * np.exp(-np.maximum(t - attack, 0) / decay)
    fade = min(n(.008), len(e))
    e[-fade:] *= np.linspace(1, 0, fade)
    return e


def noise(length, low, high, attack, decay):
    e = env(length, attack, decay)
    return norm(filt(rng.standard_normal(len(e)), 'bandpass', [low, high])) * e


def shape(x, attack, release):
    x = x.copy()
    a, r = min(n(attack), len(x)), min(n(release), len(x))
    x[:a] *= np.sin(np.linspace(0, np.pi / 2, a)) ** 2
    x[-r:] *= np.cos(np.linspace(0, np.pi / 2, r)) ** 2
    return x


def filt(x, kind, hz, order=2):
    # Zero phase, so crossfading filtered copies of one signal cannot comb.
    return sosfiltfilt(butter(order, hz, kind, fs=RATE, output='sos'), x, axis=0)


def rms(x):
    return np.sqrt(np.mean(np.square(x)))


def unit(x):
    return x / rms(x)


def drift(seed, spacing, low, high):
    """Smooth, irregular modulation with no period."""
    rng = np.random.default_rng(seed)
    times, values = [-spacing], [rng.uniform(low, high)]
    while times[-1] <= SECONDS:
        times.append(times[-1] + spacing * rng.uniform(.6, 1.5))
        values.append(rng.uniform(low, high))
    return PchipInterpolator(times, values)(T)


def weave(loop, seed):
    """A bed of random excerpts of a seamless loop, so the loop length is never heard."""
    rng = np.random.default_rng(seed)
    out = np.zeros(N)
    overlap = round(1.4 * RATE)
    ramp = np.sin(np.linspace(0, np.pi / 2, overlap))
    at = -overlap
    while at < N:
        length = round(rng.uniform(4.2, 7.3) * RATE)
        grain = loop[(rng.integers(len(loop)) + np.arange(length)) % len(loop)].copy()
        grain[:overlap] *= ramp
        grain[-overlap:] *= ramp[::-1]
        first, last = max(at, 0), min(at + length, N)
        out[first:last] += grain[first - at:last - at]
        at += length - overlap
    return unit(out)


def pan(x, position):
    angle = (np.clip(position, -1, 1) + 1) * np.pi / 4
    return np.column_stack((x * np.cos(angle), x * np.sin(angle)))


# Wooden deck: damped plank modes, three slightly different planks.
planks = []
for tune in (1.0, .93, 1.08):
    t = np.arange(n(.34)) / RATE
    ir = sum(a * np.sin(2 * np.pi * f * tune * U(.98, 1.02) * t + U(0, 6)) * np.exp(-t / d)
             for f, a, d in ((96, 1.0, .085), (163, .8, .065), (247, .55, .05),
                             (392, .35, .035), (640, .18, .022)))
    planks.append(ir / np.sum(np.abs(ir)) * 14)


def impact(surface, take, sample):
    if surface in ('Snow', 'Stone'):
        return sample
    out = np.zeros(n(.72 if surface == 'Water' else .45))
    def place(x, time, _pan, volume):
        # Preserve the study’s seeded stereo draws. Unreal pans the mono cue at the hoof.
        start = round(time * RATE)
        out[start:start+len(x)] += x * volume

    when, gain, pan, speed = .036, 1., 0., 470
    fore = take != 1
    hit = norm(sample)
    if fore:
        hit = filt(hit, 'lowpass', 7600, 1)
    onset = 0  # the recorded strike sits 36 ms into each take
    place(hit, onset, pan, gain * .62)

    # Body weight under the strike.
    t = np.arange(n(.19)) / RATE
    low = U(46, 54) if fore else U(54, 64)
    freq = low + 45 * np.exp(-t / .022)
    thud = np.sin(2 * np.pi * np.cumsum(freq) / RATE) * env(.19, .004, .045)
    soft = {'Grass': .85, 'Trail': 1.0, 'Wood': .7, 'Water': .45}[surface]
    place(thud, when, pan * .5, gain * soft * (.17 if fore else .13))

    if surface == 'Grass':
        place(noise(.17, 1800, 7500, .018, .042), when - .012, pan, gain * U(.07, .11))
    elif surface == 'Trail':
        place(noise(.10, 900, 5200, .003, .022), when, pan, gain * .16)
        for _ in range(int(U(10, 18) + speed / 45)):
            later = U(0, 1) ** 2 * (.07 + speed / 5000)
            place(noise(.009, U(1400, 3200), U(4800, 9500), .0004, .0016),
                  when + later, pan + U(-.18, .18), gain * U(.03, .16) * np.exp(-later / .08))
    elif surface == 'Wood':
        body = fftconvolve(filt(hit, 'bandpass', [60, 2400]), planks[rng.integers(3)])
        body = shape(norm(body[:n(.42)]), .002, .12)
        place(body, onset, pan * .7, gain * .32)
        place(body, onset + .017, -pan * .8, gain * .08)  # slap off the creek below
        place(noise(.035, 700, 4200, .0008, .006), when, pan, gain * .24)
        if take == 1:
            place(noise(.18, 420, 1050, .02, .06), .11, 0, .08)
    else:  # Water: sheet of spray, bubbles, falling drops
        force = .55 + speed / 900
        place(noise(.40, 450, 6500, .012, .085), when - .004, pan, gain * force * .40)
        place(noise(.22, 180, 1200, .008, .055), when, pan, gain * force * .28)
        for _ in range(int(U(7, 14))):
            tb = np.arange(n(U(.018, .048))) / RATE
            f0 = U(420, 1900)
            phase = 2 * np.pi * f0 * (tb + .5 * U(5, 14) * tb ** 2)
            bubble = shape(np.sin(phase) * np.exp(-tb / (tb[-1] * .3)), .002, .006)
            place(bubble, when + U(.008, .17), pan + U(-.2, .2), gain * U(.025, .085))
        for _ in range(int(U(5, 11))):
            place(noise(.012, U(1600, 3000), U(5000, 8500), .0005, .0025),
                  when + U(.13, .48), pan + U(-.35, .35), gain * U(.03, .10))
        # Leg drawn back out through the shallows.
        place(noise(.30, 500, 3600, .13, .065), when + .21, pan, gain * .14)


    return shape(out, .002, .04)


def syllable(rng, shape, length, trem=0.):
    """A bird note: pitch contour in Hz, soft edges, a little second harmonic and roughness."""
    n = round(length * RATE)
    p = np.linspace(0, 1, n)
    hz = PchipInterpolator(np.linspace(0, 1, len(shape)), shape)(p)
    hz *= 1 + .004 * np.sin(2 * np.pi * rng.uniform(24, 34) * p * length)
    phase = 2 * np.pi * np.cumsum(hz) / RATE
    env = np.sin(np.pi * p ** rng.uniform(.75, 1.05)) ** 1.8
    env *= 1 - trem * (.5 + .5 * np.sin(2 * np.pi * 42 * p * length))
    return (np.sin(phase) + .09 * np.sin(2 * phase + .7)) * env


def phrase(species, seed):
    rng = np.random.default_rng(seed)
    pitch = rng.uniform(.96, 1.04)
    out = np.zeros(2 * RATE)
    at = 0.

    def add(shape, length, gap, level=1., trem=0.):
        nonlocal at
        length *= rng.uniform(.9, 1.1)
        x = syllable(rng, np.array(shape) * pitch * rng.uniform(.988, 1.012), length, trem) * level
        first = round(at * RATE)
        out[first:first + len(x)] += x
        at += length + gap * rng.uniform(.8, 1.3)

    if species == 'whistler':
        add([3950, 4180, 4090], .25, .11)
        add([3620, 3480, 3390], .34, .05, .8)
    elif species == 'triller':
        count = int(rng.integers(9, 14))
        for i in range(count):
            lift = 1 + .09 * np.sin(np.pi * i / count)
            add(np.array([6100, 5400, 4550]) * lift, .033, .022,
                .35 + .65 * np.sin(np.pi * (i + .6) / (count + .4)))
    else:
        add([2350, 2900, 3150], .13, .07, .75)
        add([3300, 2500, 2250, 2700], .19, .13, 1, .25)
        add([2600, 3450, 2950], .11, .045, .65)
        if rng.random() < .65:
            add([2900, 2150, 2050], .22, .02, .5, .4)
    return out[:round((at + .02) * RATE)]


def valley_response():
    n = round(1.5 * RATE)
    t = np.arange(n) / RATE
    ir = np.random.default_rng(80).standard_normal((n, 2)) * np.exp(-t / .3)[:, None]
    ir *= np.clip((t - .035) / .03, 0, 1)[:, None]
    ir = filt(ir, 'lowpass', 4200)
    return ir / np.sqrt(np.sum(ir ** 2, axis=0))



def forest(wind, save):
    # Four staggered stands of pines surround a slower, diffuse bed.
    air = np.column_stack([filt(weave(wind, s), 'bandpass', [200, 1100]) for s in (11, 12)])
    canopy = unit(air) * drift(13, 4.5, .7, 1.25)[:, None]
    gust = drift(21, 3.2, .35, 1.25)
    for i, pos in enumerate([-.85, -.3, .4, .88]):
        leaves = unit(filt(weave(wind, 30+i), 'bandpass', [850, 7800]))
        canopy += pan(leaves * np.roll(gust, round(i*.45*RATE)) ** 1.6, pos)
    rush = unit(filt(rng.standard_normal((N,2)), 'bandpass', [180,850]))
    rush += .46 * unit(filt(rng.standard_normal((N,2)), 'bandpass', [1400,4800]))
    for name, x in [('Wind', canopy), ('Rush', rush * drift(61,.17,.55,1.3)[:,None])]:
        a = np.linspace(0, np.pi/2, RATE)[:,None]
        x[:RATE] = x[:RATE]*np.sin(a) + x[-RATE:]*np.cos(a)
        save(name, x[:-RATE], .2)
    ir = valley_response().mean(axis=1)
    for i, species in enumerate(('whistler', 'triller', 'fluter')):
        dry = phrase(species, 100+i)
        call = fftconvolve(dry, ir)*.25
        call[:len(dry)] += dry
        save('Bird'+str(i), call, .14)
