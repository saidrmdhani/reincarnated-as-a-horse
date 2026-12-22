"""Check the water mesh envelope against the terrain generator without Blender."""

from math import ceil, dist

import ground


def samples(start, end):
    steps = max(1, ceil(dist(start, end) * 8))
    for step in range(steps + 1):
        t = step / steps
        yield tuple(a + (b - a) * t for a, b in zip(start, end))


def check_stream_ends():
    faces = list(ground.water_faces())
    low, high = ground.EDGE[2:]
    # Include both end caps and the two long sides outside the riding area.
    edges = [(faces[0][0], faces[0][1]), (faces[-1][3], faces[-1][2])]
    for a, b, c, d in faces:
        if d[1] <= low or a[1] >= high:
            edges.extend(((a, d), (b, c)))

    for noise in (-0.5, 0.0, 0.5):
        def terrain(x, y):
            return ground.beyond(x, y, lambda *_: noise)

        for start, end in edges:
            for x, y, z in samples(start, end):
                assert terrain(x, y) > z, f"Exposed water edge at ({x:.2f}, {y:.2f}), noise {noise}"

        # A buried perimeter must still leave one open channel from the valley to each end.
        for y in (*range(-128, int(low)), *range(int(high) + 1, 73)):
            a, b = ground.water_edges(y)
            x = (a[0] + b[0]) / 2
            assert faces[0][0][1] < y < faces[-1][3][1], f"Missing water row at y={y}"
            assert terrain(x, y) < a[2], f"Dry channel center at ({x:.2f}, {y:.2f}), noise {noise}"


if __name__ == "__main__":
    check_stream_ends()
