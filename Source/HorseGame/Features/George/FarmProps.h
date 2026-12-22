#pragma once
// George: the low-poly things in his yard. Plain C++20 with no Unreal types.
//
// Every shape stands on the ground at its own point in Farm.h with yaw 0, except prop(), which is
// centred on its box.
//
// Look  Warm weathered timber against the meadow: pale boards, dark posts, a rust roof and a few cold
//       accents (his coat, a lantern) so each thing reads at 10 to 20 m. Every solid is closed and wound
//       outward. Wood is flat colour; only foliage and bark get grain.
#include "Features/George/Farm.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace george::props
{
using lowpoly::Shape;

namespace detail
{
using namespace lowpoly;

inline constexpr double kSink = -1.5; // Things sink a little so the field's bumps never lift them off it.

inline double noise(double a, double b = 0, double c = 0)
{
    const double v = std::sin(a * 12.9898 + b * 78.233 + c * 37.719) * 43758.5453;
    return (v - std::floor(v)) * 2 - 1; // -1 to 1, the same every time
}

struct Mat
{
    uint32_t hex;
    double grain = 0; // random tint per triangle
    double punch = 1; // how strongly the facing shades it
    constexpr Mat(uint32_t h, double g = 0, double p = 1) : hex(h), grain(g), punch(p) {}
};

inline Paint tone(uint32_t hex, double k)
{
    const auto channel = [&](int shift) { return uint32_t(std::clamp(std::lround(((hex >> shift) & 255) * k), 0L, 255L)); };
    return paint(channel(16) << 16 | channel(8) << 8 | channel(0));
}

// Sun from the south-west and above, so tops are brightest and no side goes black.
inline double sunlit(Vec n) { return .86 + .22 * std::max(n.z, -.3) + .05 * n.x - .05 * n.y; }

inline void tri(Shape& s, Vec a, Vec b, Vec c, Vec inside, Mat m)
{
    if (length(cross(c - a, b - a)) < 1e-6)
        return;
    if (dot(cross(c - a, b - a), a - inside) < 0)
        std::swap(b, c);
    const Vec n = unit(cross(c - a, b - a)), g = (a + b + c) * (1. / 3);
    face(s, a, b, c, tone(m.hex, (1 + m.punch * (sunlit(n) - 1)) * (1 + m.grain * noise(g.x, g.y, g.z))));
}
inline void quad(Shape& s, Vec a, Vec b, Vec c, Vec d, Vec inside, Mat m)
{
    tri(s, a, b, c, inside, m);
    tri(s, a, c, d, inside, m);
}

// A closed solid from two matching rings of four corners, p[0..3] and p[4..7], each in order round.
inline void solid(Shape& s, const Vec (&p)[8], Mat m)
{
    Vec in{};
    for (const Vec& v : p)
        in = in + v;
    in = in * (1. / 8);
    constexpr int f[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    for (const auto& q : f)
        quad(s, p[q[0]], p[q[1]], p[q[2]], p[q[3]], in, m);
}

// A level-ended block that can narrow or lean towards its top.
inline void prism(Shape& s, Vec c0, double hx0, double hy0, Vec c1, double hx1, double hy1, Mat m)
{
    const Vec p[8] = {c0 + Vec{hx0, hy0, 0}, c0 + Vec{-hx0, hy0, 0}, c0 + Vec{-hx0, -hy0, 0}, c0 + Vec{hx0, -hy0, 0},
                      c1 + Vec{hx1, hy1, 0}, c1 + Vec{-hx1, hy1, 0}, c1 + Vec{-hx1, -hy1, 0}, c1 + Vec{hx1, -hy1, 0}};
    solid(s, p, m);
}
inline void box(Shape& s, Vec lo, Vec hi, Mat m, Vec lean = {})
{
    const Vec c{(lo.x + hi.x) / 2, (lo.y + hi.y) / 2, 0};
    prism(s, c + Vec{0, 0, lo.z}, (hi.x - lo.x) / 2, (hi.y - lo.y) / 2, c + Vec{0, 0, hi.z} + lean, (hi.x - lo.x) / 2, (hi.y - lo.y) / 2, m);
}
// A board along X with its own slope top and bottom.
template <class Low, class High>
inline void slab(Shape& s, double x0, double x1, double y0, double y1, Low low, High high, Mat m)
{
    const Vec p[8] = {{x0, y0, low(x0)}, {x0, y1, low(x0)}, {x0, y1, high(x0)}, {x0, y0, high(x0)},
                      {x1, y0, low(x1)}, {x1, y1, low(x1)}, {x1, y1, high(x1)}, {x1, y0, high(x1)}};
    solid(s, p, m);
}
// A square-sectioned stick between two points.
inline void beam(Shape& s, Vec a, Vec b, double w, double h, Mat m)
{
    const Vec axis = unit(b - a);
    const Vec u = unit(cross(axis, std::abs(axis.z) > .95 ? Vec{0, 1, 0} : Vec{0, 0, 1})) * (w / 2);
    const Vec v = unit(cross(u, axis)) * (h / 2);
    const Vec p[8] = {a + u + v, a - u + v, a - u - v, a + u - v, b + u + v, b - u + v, b - u - v, b + u - v};
    solid(s, p, m);
}

struct Ring
{
    double z, r, dx = 0, dy = 0;
};
struct Lathe
{
    int sides = 8;
    double turn = 0;
    std::vector<Mat> bands{0x808080}; // one per band, the last repeats
    bool lowCap = true, highCap = true;
    Mat capLow{0}, capHigh{0}; // black means "as the first or last band"
    bool inward = false;       // the wall of a hollow: its faces look towards the axis
};
// A turned shape: rings from low to high, each a regular polygon about a vertical axis.
inline void lathe(Shape& s, Vec c, const std::vector<Ring>& rings, const Lathe& o)
{
    const int n = int(rings.size());
    const auto at = [&](int k, int i)
    { return rim(Vec{c.x + rings[k].dx, c.y + rings[k].dy, c.z + rings[k].z}, rings[k].r, o.turn + 360. * i / o.sides); };
    const auto axis = [&](int k, double z) { return Vec{c.x + rings[k].dx, c.y + rings[k].dy, c.z + z}; };
    for (int k = 0; k + 1 < n; ++k)
    {
        const Mat m = o.bands[std::min<size_t>(k, o.bands.size() - 1)];
        const Vec mid = (axis(k, rings[k].z) + axis(k + 1, rings[k + 1].z)) * .5;
        for (int i = 0; i < o.sides; ++i)
        {
            const Vec p = at(k, i), q = at(k, i + 1), r = at(k + 1, i + 1), t = at(k + 1, i);
            for (const auto& corners : {std::array<Vec, 3>{p, q, r}, std::array<Vec, 3>{p, r, t}})
            {
                const Vec g = (corners[0] + corners[1] + corners[2]) * (1. / 3);
                const Vec inside = o.inward ? g + Vec{g.x - mid.x, g.y - mid.y, 0} * 4 : mid;
                tri(s, corners[0], corners[1], corners[2], inside, m);
            }
        }
    }
    if (o.lowCap && rings.front().r > 0)
    {
        const Vec top = axis(0, rings[0].z), in = o.inward ? top + Vec{0, 0, -5} : axis(0, (rings[0].z + rings[1].z) / 2);
        for (int i = 0; i < o.sides; ++i)
            tri(s, top, at(0, i), at(0, i + 1), in, o.capLow.hex ? o.capLow : o.bands.front());
    }
    if (o.highCap && rings.back().r > 0)
    {
        const Vec top = axis(n - 1, rings[n - 1].z), in = o.inward ? top + Vec{0, 0, 5} : axis(n - 1, (rings[n - 1].z + rings[n - 2].z) / 2);
        for (int i = 0; i < o.sides; ++i)
            tri(s, top, at(n - 1, i), at(n - 1, i + 1), in, o.capHigh.hex ? o.capHigh : o.bands.back());
    }
}

// A leafy clump: two staggered rings and two poles, flat on the bottom so a crown has an underside.
inline void blob(Shape& s, Vec c, double r, double hz, int seed, Mat m, double floor)
{
    Vec a[6], b[6];
    const auto lift = [&](Vec v)
    {
        v.z = std::max(v.z, floor);
        return v;
    };
    for (int i = 0; i < 6; ++i)
    {
        a[i] = lift(rim({c.x, c.y, c.z + .32 * hz * r + 5 * noise(seed, i, 1)}, r * (.93 + .09 * noise(seed, i, 2)), 60. * i + 12 * noise(seed, i, 3)));
        b[i] = lift(rim({c.x, c.y, c.z - .22 * hz * r + 4 * noise(seed, i, 4)}, r * (.97 + .08 * noise(seed, i, 5)), 60. * i + 30 + 12 * noise(seed, i, 6)));
    }
    const Vec top = c + Vec{5 * noise(seed, 7), 5 * noise(seed, 8), .72 * hz * r}, bottom = lift(c + Vec{0, 0, -.55 * hz * r});
    for (int i = 0; i < 6; ++i)
    {
        const int j = (i + 1) % 6;
        tri(s, top, a[i], a[j], c, m);
        tri(s, a[i], b[i], a[j], c, m);
        tri(s, b[i], a[j], b[j], c, m);
        tri(s, bottom, b[j], b[i], c, m);
    }
}

inline double roofTop(double x) { return kHutFront - (x + kHutHalfX) * (kHutFront - kHutBack) / (2 * kHutHalfX); }

inline constexpr double kOatsFloor = 27.5; // the heap grows from here
inline constexpr double kLeanDown = 18.5, kLeanAside = -5; // the loose rail's hang, degrees
inline constexpr double kNail = -143;                      // where it hangs, from the middle of its bay

inline Shape apple(int i)
{
    Shape s;
    constexpr uint32_t reds[] = {0xc8332a, 0xd8503a, 0xb62d33};
    const double tall = i == 1 ? 1.0 : i == 2 ? .97 : .98, wide = i == 2 ? 1 : .97;
    Lathe o;
    o.sides = 8 - i % 2 + i / 2; // 8, 7, 9
    o.turn = 17. * i;
    o.bands = {reds[i], reds[i], 0xe07a3c, reds[i], reds[i]};
    o.bands[2] = Mat{i == 1 ? 0xe8963fu : 0xe07a3cu};
    for (Mat& m : o.bands)
        m.grain = .07;
    const std::vector<Ring> rings = {{-11.6 * tall, 0}, {-10.4 * tall, 6.4 * wide}, {-4.6 * tall, 11.7 * wide}, {1 * tall, 13 * wide},
                                     {6.4 * tall, 11.6 * wide}, {10.4 * tall, 6.8 * wide}, {11.4 * tall, 4}};
    lathe(s, {}, rings, o);
    const double lean = i == 1 ? 2 : i == 2 ? -1.5 : .5;
    beam(s, {0, 0, 9.5}, {lean, 0, 13}, 1.8, 1.8, 0x5a3b22);
    // A leaf: a thin kite, closed on both faces.
    const Vec tail{lean, 0, 12.4}, tip{lean + 9.5, 2.4 + i, 14.4}, right{lean + 5, 4.4, 13.8}, left{lean + 5, -1.8, 14.5};
    const Vec ridge{lean + 5.2, 1.4, 15.3}, belly{lean + 5.2, 1.4, 13.2}, in = (tail + tip + right + left) * .25;
    for (const auto& edge : {std::array<Vec, 2>{tail, right}, std::array<Vec, 2>{right, tip}, std::array<Vec, 2>{tip, left},
                             std::array<Vec, 2>{left, tail}})
    {
        tri(s, ridge, edge[0], edge[1], in, Mat{0x5f9b3a, 0, 1});
        tri(s, belly, edge[0], edge[1], in, Mat{0x477d2e, 0, 1});
    }
    return s;
}
} // namespace detail

inline Shape hut()
{
    using namespace detail;
    Shape s;
    constexpr double H = kHutHalfX, W = kHutHalfY;
    constexpr uint32_t stone = 0x8e897c, post = 0x5a3a25, plankA = 0xd6ab6c, plankB = 0xc29a5d, roofA = 0x94482f, roofB = 0x7d3b2b,
                       timber = 0x6d4a30;
    const auto under = [](double x) { return roofTop(x) - 14; }; // the roof's underside

    // Four stout posts on flat stones, with a header across each pair and rafters along the slope.
    for (const double sx : {-1., 1.})
    {
        const double x = sx < 0 ? -H + 8 : H - 11;
        for (const double sy : {-1., 1.})
        {
            const double y = sy * (W - 9);
            box(s, {x - 11, y - 11, kSink}, {x + 11, y + 11, 4}, stone);
            box(s, {x - 8, y - 8, 3}, {x + 8, y + 8, under(x) - 22}, post, {-sx * 1.2, -sy * 1.2, 0});
        }
        box(s, {x - 8, -W - 8, under(x) - 22}, {x + 8, W + 8, under(x) - 10}, timber);
    }
    for (const double y : {-150., -50., 50., 150.})
        slab(s, -126, 126, y - 5, y + 5, [&](double x) { return under(x) - 10; }, [&](double x) { return under(x) + 1; }, timber);

    // The roof: five boards with a thick edge and an overhang all round, and battens across them.
    for (int j = 0; j < 5; ++j)
        slab(s, -126 + 4 * noise(j, 1), 126 + 4 * noise(j, 2), -190 + 76. * j, -190 + 76. * (j + 1), under, roofTop, j % 2 ? roofB : roofA);
    for (const double x : {-70., 5., 80.})
        slab(s, x - 5, x + 5, -188, 188, [](double v) { return roofTop(v) - 1; }, [](double v) { return roofTop(v) + 5; }, 0x5c2e22);

    // Back wall of upright boards, a little uneven in height. It fills the block's back wall.
    // Every other board laps over its neighbours, so no daylight shows between them.
    for (int j = 0; j < 8; ++j)
    {
        const double lap = j % 2 ? 1.5 : 0, back = j % 2 ? 1 : 0;
        box(s, {H - 6 + back, std::max(-W, -W + 40. * j - lap), kSink}, {H + 6 - back, std::min(W, -W + 40. * (j + 1) + lap), 196 + 2 * noise(j, 3)},
            j % 2 ? plankB : plankA);
    }
    // Low side walls of horizontal boards with a gap under the roof, and a frieze board beneath the roof.
    for (const double sy : {-1., 1.})
    {
        for (int k = 0; k < 4; ++k)
        {
            const double z0 = k ? 33. * k : kSink;
            box(s, {-H + 12 + 3 * noise(k, sy, 4), sy * W - 6, z0}, {H - 1 + 2 * noise(k, sy, 5), sy * W + 6, 30. + 33. * k}, (k + (sy > 0)) % 2 ? plankB : plankA);
        }
        slab(s, -H + 12, H, sy * W - 6, sy * W + 6, [&](double x) { return under(x) - 34; }, [&](double x) { return under(x) + 1; }, plankB);
    }

    // His things. A coat on a peg at the back wall.
    constexpr uint32_t coat = 0x2f6f90;
    box(s, {78, -73, 148}, {H, -67, 154}, timber);
    prism(s, {82, -70, 72}, 3.5, 18, {82, -70, 146}, 3.5, 12, coat);
    for (const double sy : {-1., 1.})
        prism(s, {82, -70 + sy * 21, 84}, 3, 4.5, {82, -70 + sy * 20, 140}, 3, 4, 0x275c78);
    box(s, {79, -79, 140}, {85, -61, 148}, 0xe8dcc0); // the collar
    // A shelf with a jar, a book and a tin.
    box(s, {68, 30, 118}, {H, 112, 123}, plankA);
    for (const double y : {38., 104.})
        box(s, {81, y - 2.5, 100}, {H, y + 2.5, 118}, timber);
    box(s, {74, 44, 123}, {83, 55, 135}, 0xe9dcc0);
    box(s, {73, 43, 135}, {84, 56, 138}, 0x7d3b2b);
    box(s, {71, 68, 123}, {86, 92, 129}, 0xa8392b);
    box(s, {76, 96, 123}, {84, 106, 131}, 0xe7b44a);
    // A lantern on a chain from the rafter over the cot's foot.
    box(s, {29, 48, 190}, {31, 52, under(30) - 10}, 0x35302c);
    box(s, {23, 44, 170}, {37, 58, 172.5}, 0x35302c);
    box(s, {24.5, 45.5, 172.5}, {35.5, 56.5, 188}, 0xffc95c);
    prism(s, {30, 51, 188}, 7.5, 7.5, {30, 51, 192}, 3, 3, 0x35302c);
    return s;
}

inline Shape cot()
{
    using namespace detail;
    Shape s;
    constexpr uint32_t frame = 0x7a5232, leg = 0x5a3b26;
    for (const double sx : {-1., 1.})
        for (const double sy : {-1., 1.})
            box(s, {sx * 35 - 3.5, sy * 94 - 3.5, kSink}, {sx * 35 + 3.5, sy * 94 + 3.5, 28}, leg, {sx * -.8, sy * -.8, 0});
    for (const double sx : {-1., 1.})
        box(s, {sx * 35.5 - 2.5, -100, 25}, {sx * 35.5 + 2.5, 100, 34}, frame);
    for (const double sy : {-1., 1.})
        box(s, {-38, sy * 97.5 - 2.5, 26}, {38, sy * 97.5 + 2.5, 33}, frame);
    box(s, {-33, -96, 30}, {33, 96, 34}, 0xb5a07a); // the canvas
    box(s, {-34, -96.5, 34}, {34, 96.5, 38}, 0xd9c89c); // the mattress
    constexpr uint32_t stripes[] = {0xa8392b, 0xe8d6a6, 0x2d7d78};
    for (int j = 0; j < 6; ++j)
        box(s, {-37, -48 + 24.6 * j, 35}, {37, -48 + 24.6 * (j + 1) + (j == 5 ? 0 : .05), 41}, stripes[j % 3]);
    prism(s, {0.5, -76, 36}, 27, 18, {0, -76.5, kCotTop}, 23, 14, 0xf0e4c4); // the pillow
    return s;
}

inline Shape trough()
{
    using namespace detail;
    Shape s;
    constexpr uint32_t wood = 0xa9723f, leg = 0x6e4a2f, inner = 0x7d5430;
    for (const double sx : {-1., 1.})
        for (const double sy : {-1., 1.})
            box(s, {sx * 21 - 6, sy * 100 - 6, kSink}, {sx * 21 + 6, sy * 100 + 6, 24}, leg);
    box(s, {-29, -112, 22}, {29, 112, 28}, inner); // floor
    for (const double sx : {-1., 1.})
        prism(s, {sx * 24, 0, 22}, 5, 120, {sx * 30, 0, kTroughTop}, 4, 120, wood);
    for (const double sy : {-1., 1.})
        prism(s, {0, sy * 112, 22}, 27, 5, {0, sy * 116, kTroughTop - 1.2}, 30, 4, wood);
    return s;
}

inline Shape oats()
{
    using namespace detail;
    Shape s;
    prism(s, {0, 0, kOatsFloor}, 18, 102, {0, 0, 51}, 11, 90, 0xe3b94f);
    prism(s, {0, 0, 49}, 11, 80, {0, 0, 57}, 4, 58, 0xf0cc6a);
    prism(s, {-6, 40, 47}, 9, 14, {-6, 40, 56}, 3, 7, 0xe8c25c); // a lump
    return s;
}

inline Shape tree()
{
    using namespace detail;
    Shape s;
    Lathe o;
    o.sides = 7;
    o.bands = {Mat{0x6a4a30, .05}, Mat{0x5f4029, .05}, Mat{0x553a26, .05}, Mat{0x4d3422, .05}};
    o.highCap = false;
    lathe(s, {}, {{kSink, 20}, {50, 17, 1, -.5}, {130, 15.5, 3, -1.5}, {200, 14, 5, -2.5}, {240, 11, 6, -3}}, o);
    constexpr double low = kCrownLow + 3;
    // The trunk forks below the crown. These limbs are bare wood; only foliage must clear kCrownLow.
    for (const Vec end : {Vec{-85, -35, 290}, Vec{70, -60, 285}, Vec{15, 85, 295}, Vec{-60, 70, 300}, Vec{0, 0, 320}})
        beam(s, {5, -3, 175}, end, 13, 13, 0x4d3422);
    // The crown: one broad dome with clumps breaking its edge. Few layers, or it reads as a pine.
    struct Clump
    {
        double x, y, z, r, hz;
    };
    const Clump clumps[] = {{5, 0, 322, 142, .95},   {104, 12, 292, 74, 1.1},  {38, 100, 300, 78, 1.1}, {-62, 88, 290, 76, 1.1},
                            {-106, -8, 304, 76, 1.1}, {-48, -98, 292, 78, 1.1}, {54, -90, 304, 74, 1.1}, {-38, 30, 392, 80, .95},
                            {48, -26, 384, 82, .95}};
    int seed = 0;
    for (const Clump& c : clumps)
    {
        const uint32_t green = seed % 3 == 0 ? 0x7ba23f : seed % 3 == 1 ? 0x6d9a3a : 0x84a840;
        blob(s, {c.x, c.y, c.z}, c.r, c.hz, ++seed, Mat{green, .1, 1.5}, low);
    }
    // Apples where a rider from the west sees them, just under the crown's edge.
    constexpr double centres[][3] = {{-112, -42, 240}, {-122, 34, 246}, {-84, 92, 244}, {-40, -102, 242},
                                      {60, -96, 240},   {100, 40, 238},  {-70, -86, 250}, {-110, 78, 252}};
    for (const auto& a : centres)
        lathe(s, {a[0], a[1], a[2]}, {{-7, 0}, {0, 8.2}, {6.5, 0}}, Lathe{.sides = 6, .bands = {Mat{0xd2382b, .08, 1.6}}});
    return s;
}

inline Shape crate()
{
    using namespace detail;
    Shape s;
    constexpr uint32_t slat = 0xdcae6b, slatB = 0xcf9f5c, corner = 0x8a5a33;
    box(s, {-31, -31, 6}, {31, 31, 10}, 0x7a5530); // floor, its top at 10
    for (const double sx : {-1., 1.})
        for (const double sy : {-1., 1.})
            box(s, {sx * 30.5 - 3.5, sy * 30.5 - 3.5, kSink}, {sx * 30.5 + 3.5, sy * 30.5 + 3.5, kCrateTop}, corner);
    constexpr double z0[] = {12, 22.5, 33}, z1[] = {19.5, 30, kCrateTop};
    for (int k = 0; k < 3; ++k)
        for (const double side : {-1., 1.})
        {
            box(s, {-33.5, side * 32 - 1.5, z0[k]}, {33.5, side * 32 + 1.5, z1[k]}, k % 2 ? slatB : slat);
            box(s, {side * 32 - 1.5, -27, z0[k]}, {side * 32 + 1.5, 27, z1[k]}, k % 2 ? slat : slatB);
        }
    return s;
}

inline Shape fence()
{
    using namespace detail;
    Shape s;
    constexpr uint32_t post = 0x65432c, rail = 0x8a6040;
    constexpr double len = kBay - 4;
    for (const double x : {-kBay, 0., kBay})
    {
        const double lean = 1.4 * noise(x, 3);
        box(s, {x - 7, -7, -2.5}, {x + 7, 7, 108}, post, {lean, 0, 0});
        prism(s, {x + lean, 0, 108}, 7, 7, {x + lean, 0, kFenceTop}, 4.5, 4.5, post);
    }
    box(s, {-kBay + 4, -4, 96}, {-kBay + 4 + len, 4, 106}, rail); // the west bay's top rail
    for (const double bay : {-kBay / 2, kBay / 2})
        box(s, {bay - len / 2, -4, 50}, {bay + len / 2, 4, 59}, 0x84593b);
    box(s, {5, -9, 98}, {9, -5, 102}, 0x27272b); // the nail the loose rail hangs from
    return s;
}

inline Shape rail()
{
    using namespace detail;
    Shape s;
    box(s, {-kBay / 2 + 2, -4, -5}, {kBay / 2 - 2, 4, 5}, 0xb98650, {0, 0, .6}); // new timber, paler than the old fence
    box(s, {-kBay / 2 + 2, -3.6, -1.2}, {-kBay / 2 + 12, 3.6, 1.2}, 0x27272b);    // the iron at the nail end
    return s;
}

inline Shape stump()
{
    using namespace detail;
    Shape s;
    Lathe bark;
    bark.sides = 9;
    bark.bands = {Mat{0x6a4429, .08}, Mat{0x5c3a24, .08}};
    bark.highCap = false; // the sawn top closes it
    constexpr double top = kStumpTop;
    lathe(s, {}, {{kSink, kStumpRadius}, {14, 24.5}, {top, 23.2}}, bark);
    // The sawn top: pale wood with darker rings, flat so each ring is one band.
    constexpr double radii[] = {23.2, 17.6, 15.8, 9.8, 8.2};
    constexpr uint32_t paleA = 0xe6c387, paleB = 0xd8b073, dark = 0xa87a43;
    const auto flat = [&](double r0, double r1, uint32_t hex)
    {
        for (int i = 0; i < 9; ++i)
        {
            const double a = 40. * i, b = 40. * (i + 1);
            const Vec p = rim({0, 0, top}, r0, a), q = rim({0, 0, top}, r0, b), t = rim({0, 0, top}, r1, b), u = rim({0, 0, top}, r1, a);
            if (r1 <= 0)
                tri(s, p, q, {0, 0, top}, {0, 0, top - 10}, Mat{hex});
            else
                quad(s, p, q, t, u, {0, 0, top - 10}, Mat{hex});
        }
    };
    flat(radii[0], radii[1], paleB);
    flat(radii[1], radii[2], dark);
    flat(radii[2], radii[3], paleA);
    flat(radii[3], radii[4], dark);
    flat(radii[4], 0, paleB);
    // His lunch pail, beside it on the east side, out of the way of his legs.
    Lathe pail;
    pail.sides = 7;
    pail.bands = {Mat{0x3b86a8}, Mat{0x2e6f8d}, Mat{0xe9dcc0}};
    pail.capHigh = Mat{0xf0e6cd};
    const Vec at{21, 25, 0};
    lathe(s, at, {{kSink, 6.2}, {13, 6.8}, {14.2, 6.8}, {17, 5.2}}, pail);
    beam(s, at + Vec{-6, 0, 16}, at + Vec{-3, 0, 20.5}, 1.6, 1.6, 0x2b2b30);
    beam(s, at + Vec{-3, 0, 20.5}, at + Vec{3, 0, 20.5}, 1.6, 1.6, 0x2b2b30);
    beam(s, at + Vec{3, 0, 20.5}, at + Vec{6, 0, 16}, 1.6, 1.6, 0x2b2b30);
    return s;
}

inline Shape prop(int i)
{
    using namespace detail;
    if (isApple(i))
        return apple(i - Apple1);
    Shape s;
    if (i == Bucket)
    {
        // A galvanised pail with an iron handle, oats showing at the top.
        Lathe wall;
        wall.bands = {Mat{0x9db1ba}, Mat{0x61767f}, Mat{0x9db1ba}, Mat{0x61767f}};
        wall.highCap = false;
        lathe(s, {}, {{-17, 13.8}, {-7, 15.4}, {-4, 15.9}, {13, 17.5}, {17, 18}}, wall);
        Lathe in;
        in.inward = true;
        in.bands = {Mat{0x7c8f97}};
        in.highCap = false;
        in.capLow = Mat{0xe3b94f, .08};
        lathe(s, {}, {{9, 15}, {17, 16.3}}, in);
        for (int k = 0; k < wall.sides; ++k)
        {
            const double a = 45. * k, b = 45. * (k + 1);
            quad(s, rim({0, 0, 17}, 18, a), rim({0, 0, 17}, 18, b), rim({0, 0, 17}, 16.3, b), rim({0, 0, 17}, 16.3, a), {0, 0, 5}, Mat{0x61767f});
        }
        constexpr double pi = 3.14159265358979;
        Vec last{-16.6, 0, 12};
        for (int k = 1; k <= 6; ++k)
        {
            const double a = pi * k / 6;
            const Vec next{-16.6 * std::cos(a), 0, 12 + 18 * std::sin(a)};
            beam(s, last, next, 2.2, 2.2, 0x2b2b30);
            last = next;
        }
        for (const double x : {-1., 1.})
            box(s, {x * 16.6 - 1.4, -2.5, 9.5}, {x * 16.6 + 1.4, 2.5, 13.5}, 0x2b2b30);
        return s;
    }
    // The toolbox: an open red box with a bar handle across the top, a hammer and a saw in it.
    constexpr uint32_t red = 0xb5392a, brass = 0xd9a441, iron = 0x6b7078, wood = 0xdca862;
    box(s, {-29.5, -14.2, -14}, {29.5, 14.2, -9}, 0x8f2d22);
    for (const double sy : {-1., 1.})
    {
        box(s, {-29.7, sy * 12.9 - 1.5, -14}, {29.7, sy * 12.9 + 1.5, 6}, red);
        box(s, {-5, sy * 14.7 - .3, -5}, {5, sy * 14.7 + .3, 3}, brass);
    }
    for (const double sx : {-1., 1.})
    {
        box(s, {sx * 28.5 - 1.5, -14.2, -14}, {sx * 28.5 + 1.5, 14.2, 5.7}, red);
        box(s, {sx * 28.5 - 1.2, -1.5, 5}, {sx * 28.5 + 1.2, 1.5, 13.7}, brass); // the handle's uprights stand on the end walls
    }
    box(s, {-28, -2.2, 11.4}, {28, 2.2, 14}, wood);
    beam(s, {-13, -6, -9}, {-8, -6, 12}, 3, 3, wood);
    box(s, {-14, -9.5, 9}, {-1, -2.5, 13.5}, iron);
    {
        const Vec plate[8] = {{6, 6, -9}, {24, 6, -9}, {24, 6, 10}, {6, 6, 4}, {6, 7.6, -9}, {24, 7.6, -9}, {24, 7.6, 10}, {6, 7.6, 4}};
        solid(s, plate, Mat{0xa3a9ae});
        box(s, {21, 5, 4}, {29, 9, 13.5}, wood);
    }
    return s;
}

// Relative to kLooseBay. It hangs from one nail until the hammering ends with `mended`.
inline Placed railAt(const State& s, double now)
{
    using namespace detail;
    const double up = s.mended ? 1 : s.act == Act::Hammer ? ease(age(s, now) / 1.5) : 0;
    const lowpoly::Quat turn = lowpoly::about({0, 0, 1}, kLeanAside * (1 - up)) * lowpoly::about({0, 1, 0}, kLeanDown * (1 - up));
    return {true, Vec{kNail, 0, 100} - turn.turn({kNail, 0, 0}), turn, 1};
}
// Relative to kTrough. It rises while he pours, stays while `fed`, and is hidden when empty.
inline Placed oatsAt(const State& s, double now)
{
    using namespace detail;
    if (!s.fed)
        return {};
    // The bucket tips 0.8 s in. The heap then grows from the floor until the pour ends.
    const double grown = s.act == Act::Pour ? ease((age(s, now) - .8) / (seconds(Act::Pour) - .8)) : 1;
    if (grown <= 0)
        return {};
    return {true, {0, 0, kOatsFloor * (1 - grown)}, {}, grown};
}
} // namespace george::props
