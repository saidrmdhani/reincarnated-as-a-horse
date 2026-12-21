"""Fixed route layout, in the same Blender metres as Pine Valley."""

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


def draw_ford(face):
    # Match the existing bed and banks at the edges of the cut.
    xs = [-10, -9.15, -7.05, -7, -6.93, -6.6, -5.2, -4, -2.8, -1.4, -1.07, -1, -0.95, 1.15, 2]
    ys = [-16, -15.3, -14.6, -13.4, -12, -10.6, -9.4, -8.7, -8]
    for j, (y, next_y) in enumerate(zip(ys, ys[1:])):
        for i, (x, next_x) in enumerate(zip(xs, xs[1:])):
            bed = -7 <= x and next_x <= -1
            colors = ("b59a6a", "c2b08a", "a39a86")
            color = colors[(i + j) % len(colors)] if bed else "78a543"
            face([(a, b, ford_floor(a, b)) for a, b in
                  [(x, y), (next_x, y), (next_x, next_y), (x, next_y)]], color)


def draw_trail(face, route, high=False):
    # Paired shoulders give each bend a readable edge without a straight-edged ribbon.
    edges = []
    for i, (x, y) in enumerate(route):
        before, after = route[max(0, i - 1)], route[min(i + 1, len(route) - 1)]
        dx, dy = after[0] - before[0], after[1] - before[1]
        length = hypot(dx, dy)
        width = 1.95 + 0.15 * sin(i * 2.1)
        edges.append([(x - dy / length * width * f, y + dx / length * width * f)
                      for f in (-1, -0.73, -0.29, 0.29, 0.73, 1)])
    for j, (start, end) in enumerate(zip(edges, edges[1:])):
        if not high and 3 <= j <= 4:
            continue  # Worn gravel is painted on the actual submerged shelf.
        for i, color in enumerate(("a59f47", "e8b775", "f2c688", "dba960", "a59f47")):
            corners = [start[i], end[i], end[i + 1], start[i + 1]]
            face([(x, y, (high_deck(x) if high and y < -22 else
                          ford_floor(x, y) if abs(y - FORD_Y) < 4 else 0) + 0.023)
                  for x, y in corners], color)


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
                (0, 0.42, light), (0.42, 0.47, "6c767a"), (0.47, 0.86, "767d76"), (0.86, 1, "c2b08a")
            ]:
                a = base + (top - base) * bottom
                b = next_base + (next_top - next_base) * bottom
                c = next_base + (next_top - next_base) * upper
                d = base + (top - base) * upper
                side = [(x, y, a), (next_x, y, b), (next_x, y, c), (x, y, d)]
                face(side if y == y0 else side[::-1], color)
        face([(x, y0, top), (next_x, y0, next_top), (next_x, y1, next_top), (x, y1, top)], "c2b08a")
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
        face([(x0, y0, z0), (x1, y0, z1), (x1, y1, z1), (x0, y1, z0)], "c2b08a")
        face([(x0, y0, -0.1), (x1, y0, -0.1), (x1, y0, z1), (x0, y0, z0)], "647679")
        face([(x1, y1, -0.1), (x0, y1, -0.1), (x0, y1, z0), (x1, y1, z1)], "879193")
