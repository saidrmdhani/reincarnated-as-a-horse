"""The shape of the valley floor, in the same Blender metres as model.py.

Everything a horse rides on stays level: the trail and its verge, both crossings, the building pads
and the date clearing. Meadow rolls away from them and climbs toward the forest edge.
ValleyGround.h mirrors height(), bank_out() and trail_y() so runtime grass sits on this ground. Change both together;
HorseGame.PineValley.GroundMatchesModel checks the samples below."""

from math import atan2, cos, degrees, exp, hypot, pi, sin

import crossing

PADS = [(17, -5, 6.0), (30, 13, 6.0), (-36, 6, 6.0), (22, 0.6, 4.5), (56.5, 4.8, 6.0)]
EDGE = (-71.0, 63.0, -65.0, 65.0)
STREAM_X = -4.0
STREAM_Z = -0.1
OUTLET_END = -146
POOL_END = 77
SAMPLES = [(-50, 30), (-30, -40), (-20, 18), (14, 32), (28, -28), (45, 40), (50, -45), (8, -38), (-62, -10)]


def smooth(a, b, x):
    t = max(0.0, min(1.0, (x - a) / (b - a)))
    return t * t * (3 - 2 * t)


def path(x):
    return 0 if x < 4 else 6 * sin((x - 4) * 0.095) ** 2


def trail_distance(x, y):
    """Distance to the closest worn route."""
    best = min(hypot(x - a, y - path(a)) for a in (x - 2, x - 1, x - 0.5, x, x + 0.5, x + 1, x + 2))
    return min(best, route_distance(x, y))


def route_distance(x, y):
    best = 1e9
    for route in crossing.ROUTES:
        for (ax, ay), (bx, by) in zip(route, route[1:]):
            dx, dy = bx - ax, by - ay
            t = max(0, min(1, ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy)))
            best = min(best, hypot(x - ax - t * dx, y - ay - t * dy))
    return best


def bank_out(y, side):
    """How far the waterline wanders outside the straight channel. Level at the bridge and arch."""
    calm = smooth(3.4, 7, abs(y)) * smooth(3, 6, abs(y - crossing.HIGH_Y))
    wave = 0.5 + 0.3 * sin(0.41 * y + 1.7 * side) + 0.2 * sin(0.93 * y - 0.8 * side)
    return 0.05 + calm * (0.2 + 1.15 * wave)


def roll(x, y):
    return (1.25 + 0.55 * sin(0.11 * x + 1.3) * cos(0.09 * y - 0.4) + 0.38 * sin(0.21 * x - 0.16 * y + 2.1)
            + 0.24 * sin(0.33 * y + 0.12 * x))


def height(x, y):
    """Dry ground, before the stream is cut into it."""
    away = min(abs(y - path(x)), route_distance(x, y))
    level = smooth(4.8, 15, away) * smooth(5.2, 15, abs(x + 4))
    for px, py, radius in PADS:
        level *= smooth(radius, radius + 8, hypot(x - px, y - py))
    left, right, low, high = EDGE
    rim = min(x - left, right - x, y - low, high - y)
    return level * (roll(x, y) + 3.4 * (1 - smooth(0, 24, rim)))


def floor(x, y):
    """The finished surface, with the channel, its wandering banks and the lower ford."""
    half = abs(x + 4)
    out = bank_out(y, -1 if x < -4 else 1)
    channel = -0.5 * (1 - smooth(2.94, 3.0 + out, half))
    ford = crossing.ford_floor(x, y) if abs(y - crossing.FORD_Y) < 4 else 0
    return min(channel, ford) if min(channel, ford) < 0 else height(x, y)


# Where the low sun stands, seen from the start. The ridge opens here and frames the mill.
SUN_BEARING = -18.0


def outlet_section(y):
    """Channel centre, half-width and bed height at the downstream bend."""
    distance = EDGE[2] - y
    center = STREAM_X - 24 * smooth(7, 61, distance)
    width = 3.6 - 1.3 * smooth(5, 59, distance)
    bed = -0.56 + 1.3 * smooth(65, 80, distance)
    return center, width, bed


def pool_section(y):
    """The waterfall's plunge pool closes behind the falling sheet."""
    width = 3.6 + 0.7 * smooth(65, 70, y) - 0.45 * smooth(72, 76, y)
    bed = -0.56 + 1.3 * smooth(72, 76, y)
    return STREAM_X, width, bed


def water_edges(y):
    low, high = EDGE[2:]
    # Overlap the banks so the terrain, rather than the mesh outline, draws the shoreline.
    if y < low:
        center, width, _ = outlet_section(y)
        half = max(width + 1.3, 5.6 - (low - y) * 0.1)
    elif y > high:
        center, width, _ = pool_section(y)
        half = max(5.6, width + 1.3)
    else:
        center, half = STREAM_X, 5.6
    return (center - half, y, STREAM_Z), (center + half, y, STREAM_Z)


def water_faces():
    """The ordered quads of the translucent stream sheet, in Blender metres."""
    low, high = EDGE[2:]
    rows = [*range(OUTLET_END, int(low) + 1), *range(-55, 56, 11),
            *range(int(high), POOL_END + 1)]
    for start, end in zip(rows, rows[1:]):
        start_left, start_right = water_edges(start)
        end_left, end_right = water_edges(end)
        yield start_left, start_right, end_right, end_left


def beyond(x, y, noise):
    """Foothills and ridges outside the riding area. noise(x, y) is roughly -1..1."""
    left, right, low, high = EDGE
    out = hypot(max(left - x, 0, x - right), max(low - y, 0, y - high))
    if out <= 0:
        return floor(x, y)
    bearing = degrees(atan2(y, x))
    gap = exp(-((bearing - SUN_BEARING) / 21) ** 2)
    hills = 15 * (1 - exp(-out / 34)) * (1 + 0.45 * noise(x * 0.021, y * 0.021))
    ridge = 1 - abs(noise(x * 0.0105 + 7, y * 0.0105 - 3))
    ridge = ridge ** 2.2 * 58 + 16 * (0.5 + 0.5 * noise(x * 0.034, y * 0.034))
    ridge *= smooth(30, 118, out) * (1 - 0.55 * smooth(150, 300, out))
    base = height(max(left, min(right, x)), max(low, min(high, y)))
    top = base + (hills + ridge) * (1 - 0.86 * gap)
    # A last, low blue ridge closes the opening far away.
    top += gap * smooth(210, 330, out) * (30 + 22 * noise(x * 0.012 + 3, y * 0.012))
    glen = min(1, smooth(4.5, 15, abs(x + 4)) + smooth(74, 79, y))
    far_ground = -0.6 + (top + 0.6) * glen
    if y < low or high < y < 80:
        downstream = y < low
        center, width, bed = outlet_section(y) if downstream else pool_section(y)
        reach = 34 + out * 0.2 if downstream else 15
        across = abs(x - center)
        # Cut banks through the glen. The bed rises beyond each visible end to bury the sheet.
        bank = smooth(width * 0.68, width + 0.85, across)
        bank_top = bed + (max(0.65, bed) - bed) * bank
        hillside = smooth(width + 0.85, reach, across)
        channel = bank_top + (top - bank_top) * hillside
        if not downstream:
            channel += (far_ground - channel) * smooth(76, 80, y)
        edge = low if downstream else high
        blend = 1 - smooth(0, 5, abs(y - edge))
        if blend > 0:
            channel += (floor(x, edge) - channel) * blend
        return channel
    return far_ground
