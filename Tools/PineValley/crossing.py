"""Fixed route layout and the arch, in the same Blender metres as Pine Valley."""

from math import hypot, sin, sqrt

FORD_Y = -12
HIGH_Y = -27
FORD = [(-10, 0), (-10, -4), (-11, -8.5), (-9, FORD_Y), (-6, FORD_Y),
        (0, FORD_Y), (5, -11), (8, -7), (10, 0)]
HIGH = [(-11, -8.5), (-14, -13), (-17, -21), (-16, -25), (-14, HIGH_Y),
        (-10, HIGH_Y), (-7, HIGH_Y), (-1, HIGH_Y), (5, HIGH_Y), (9, -24), (10, -18), (5, -11)]
ROUTES = (FORD, HIGH)


def near_route(x, y, clearance):
    for route in ROUTES:
        for (ax, ay), (bx, by) in zip(route, route[1:]):
            dx, dy = bx - ax, by - ay
            t = max(0, min(1, ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy)))
            if hypot(x - ax - t * dx, y - ay - t * dy) < clearance:
                return True
    return False


def ford_floor(x, y):
    # Bench the shallow crossing into both banks. Outside it use small, steep banks.
    blend = max(0, min(1, (4 - abs(y - FORD_Y)) / 1.45))
    bank = abs(x + 4)
    base = -0.5 * max(0, min(1, (3.05 - bank) / 0.12))
    shelf = -0.31 * max(0, min(1, (5.15 - bank) / 2.55))
    return base * (1 - blend) + shelf * blend


def high_deck(x):
    return 1.78 * max(0, min(1, (x + 14) / 7, (6 - x) / 7))


def draw_setts(face):
    """Worn stone setts over the arch. Loose ones thin out where each ramp meets the soil."""
    rows, across = 48, 7
    for j in range(rows):
        x, next_x = -14 + 20 * j / rows, -14 + 20 * (j + 1) / rows
        end = min(x + 14, 6 - next_x)
        for i in range(-1, across):
            chance = abs(sin(j * 12.9898 + i * 78.233) * 43758.5453) % 1
            if chance > 0.45 + end * 0.5:
                continue
            a = max(-1.94, -1.94 + (i + 0.5 * (j % 2) + 0.16 * chance) * 3.88 / across)
            b = min(1.94, -1.94 + (i + 1 + 0.5 * (j % 2)) * 3.88 / across)
            if b - a < 0.12:
                continue
            color = ("a89a84", "9a8f80", "b5a78c", "8f877c", "a39479")[int(chance * 97) % 5]
            face([(u, HIGH_Y + v, high_deck(u) + 0.023) for u, v in
                  [(x + 0.03, a + 0.02), (next_x - 0.01, a + 0.03), (next_x - 0.02, b - 0.02), (x + 0.02, b - 0.01)]], color)


def draw_high_span(face, block):
    # Masonry arch. The water stays continuous and visible through the opening.
    for index in range(20):
        x, next_x = -8 + index * 0.4, -8 + (index + 1) * 0.4
        y0, y1 = HIGH_Y - 1.98, HIGH_Y + 1.98
        top, next_top = high_deck(x), high_deck(next_x)
        base, next_base = [1.34 * sqrt(max(0, 1 - ((a + 4) / 3.5) ** 2)) - 0.45
                           for a in (x, next_x)]
        light = ("647679", "879193", "6c767a")[index % 3]
        for y in (y0, y1):
            # Low sandstone voussoirs, recessed mortar, then a continuous coping course.
            for bottom, upper, color in [
                (0, 0.42, light), (0.42, 0.47, "6c767a"), (0.47, 0.86, "767d76"), (0.86, 1, "b5a78c")
            ]:
                a = base + (top - base) * bottom
                b = next_base + (next_top - next_base) * bottom
                c = next_base + (next_top - next_base) * upper
                d = base + (top - base) * upper
                side = [(x, y, a), (next_x, y, b), (next_x, y, c), (x, y, d)]
                face(side if y == y0 else side[::-1], color)
        face([(x, y0, top), (next_x, y0, next_top), (next_x, y1, next_top), (x, y1, top)], "bc8748")
        face([(x, y1, base), (next_x, y1, next_base), (next_x, y0, next_base), (x, y0, base)], "6c767a")
    for x in (-7.4, -5.7, -4, -2.3, -0.6):
        for y in (HIGH_Y - 1.9, HIGH_Y + 1.9):
            block(x, y, high_deck(x) + 0.38, 0.23, 0.29, 0.8, "985b38")
    for y in (HIGH_Y - 1.9, HIGH_Y + 1.9):
        block(-4, y, 2.43, 6.82, 0.14, 0.12, "ae7141")
    # Wedges under the climb keep the edges grounded.
    for x0, x1 in [(-14, -8), (0, 6)]:
        y0, y1 = HIGH_Y - 1.98, HIGH_Y + 1.98
        z0, z1 = high_deck(x0), high_deck(x1)
        face([(x0, y0, z0), (x1, y0, z1), (x1, y1, z1), (x0, y1, z0)], "bc8748")
        face([(x0, y0, -0.1), (x1, y0, -0.1), (x1, y0, z1), (x0, y0, z0)], "647679")
        face([(x1, y1, -0.1), (x0, y1, -0.1), (x0, y1, z0), (x1, y1, z1)], "879193")
