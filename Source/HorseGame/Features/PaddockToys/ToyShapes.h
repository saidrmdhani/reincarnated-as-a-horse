#pragma once
#include "Foundation/LowPoly.h"

namespace paddocktoys
{
using namespace lowpoly;

// Slats, rails and spokes use the same sawn cross section.
inline void timber(Shape& s, Vec a, Vec b, double width, double height, uint32_t colour)
{
    const Vec axis = unit(b - a);
    const Vec u = unit(cross(axis, std::abs(axis.z) > .95 ? Vec{0, 1, 0} : Vec{0, 0, 1})) * (width / 2);
    const Vec v = unit(cross(u, axis)) * (height / 2);
    const Vec corners[] = {u + v, v - u, (u + v) * -1, u - v};
    const Vec middle = (a + b) * .5;
    for (int i = 0; i < 4; ++i)
    {
        const Vec p = corners[i], q = corners[(i + 1) % 4];
        outward(s, a + p, a + q, b + q, middle, paint(colour));
        outward(s, a + p, b + q, b + p, middle, paint(colour));
        outward(s, a, a + p, a + q, middle, paint(colour));
        outward(s, b, b + p, b + q, middle, paint(colour));
    }
}

inline Shape bale(int number)
{
    Shape s;
    constexpr uint32_t ties[] = {0x993c29, 0x207971, 0x524774, 0x436239, 0x344962};
    const auto tie = ties[(number - 1) % 5];
    // Cut straw around a softened rectangular cross-section with a darker under-layer.
    constexpr Vec edge[] = {{0, 33, 21},   {0, 42, 13},   {0, 42, -14}, {0, 34, -21},
                            {0, -34, -21}, {0, -42, -14}, {0, -42, 13}, {0, -33, 21}};
    for (int k = 0; k < 8; ++k)
    {
        const Vec p = edge[k], q = edge[(k + 1) % 8];
        for (int stripe = 0; stripe < 7; ++stripe)
        {
            const Vec a = p + (q - p) * (stripe / 7.), b = p + (q - p) * ((stripe + 1) / 7.);
            const Vec left{-59. - std::sin(stripe * 24. + k), 0, 0}, right{59. + std::sin(stripe * 7. + k), 0, 0};
            const auto tint = paint(stripe % 3 == 0 ? 0xe7ad47 : stripe % 3 == 1 ? 0xf0bf54 : 0xe5a943);
            outward(s, left + a, left + b, right + b, {}, tint);
            outward(s, left + a, right + b, right + a, {}, tint);
            for (Vec end : {left, right})
                outward(s, end * .96, end + a, end + b, {}, paint(k % 2 ? 0xc38231 : 0xd89538));
        }
        for (double x : {-31., 31.})
            timber(s, Vec{x, 0, 0} + p * 1.035, Vec{x, 0, 0} + q * 1.035, 5, 3, tie);
    }
    // Tally marks remain distinct even if players cannot distinguish the twine colours.
    for (double side : {-1., 1.})
        for (int i = 0; i < number; ++i)
        {
            const double x = 8. * (i - (number - 1) * .5);
            timber(s, {x - 1, 42.3 * side, -8}, {x + 1, 42.3 * side, 8}, 3, 3, 0x684027);
        }
    return s;
}

inline Shape wheel()
{
    Shape s;
    for (int i = 0; i < 16; ++i)
    {
        auto point = [](double i0, double r)
        {
            const auto v = rim({}, r, 22.5 * i0);
            return Vec{v.x, 0, v.y};
        };
        timber(s, point(i, 38), point(i + 1, 38), 9, 14, 0x934825);
        timber(s, point(i, 43), point(i + 1, 43), 4, 15, 0x393737);
        if (!(i % 2))
            timber(s, {}, point(i, 37), 6, 8, 0xc37938);
    }
    timber(s, {0, -12, 0}, {0, 12, 0}, 20, 20, 0x603526);
    timber(s, {0, -14, 0}, {0, 14, 0}, 11, 11, 0xeab45b);
    return s;
}

inline Shape cart()
{
    Shape s;
    constexpr uint32_t oak = 0x8d4832, iron = 0x343539;
    for (int i = 0; i < 8; ++i)
    {
        const double y = (i - 3.5) * 27;
        timber(s, {-170, y, 0}, {170, y, 0}, 26, 16, i % 2 ? 0xbf7841 : 0xac6134);
    }
    for (double x : {-113., 113.})
        timber(s, {x, -137, -18}, {x, 137, -18}, 19, 19, iron);
    for (double side : {-1., 1.})
    {
        const double y = side * 106;
        for (double x : {-151., 0., 151.})
        {
            timber(s, {x, y, -9}, {x, y, 53}, 14, 14, oak);
            timber(s, {x, y, 49}, {x, y, 55}, 16, 16, iron);
        }
        for (double z : {18., 40.})
            timber(s, {-166, y, z}, {165, y, z}, 10, 15, 0xa8442a);
        timber(s, {115, y * .7, -6}, {342, side * 12, 20}, 13, 12, oak);
    }
    timber(s, {-164, -108, 11}, {-164, 108, 11}, 12, 8, oak);
    timber(s, {164, -108, 24}, {164, 108, 24}, 12, 32, 0xa8442a);
    // Brass tow ring and a teal-wrapped brake handle.
    for (int i = 0; i < 12; ++i)
        timber(s, rim({360, 0, 20}, 24, 30 * i), rim({360, 0, 20}, 24, 30 * (i + 1)), 7, 7, 0xffbb47);
    for (double x : {-37., 37.})
        timber(s, {x, 106, 30}, {x, 154, 30}, 9, 10, iron);
    timber(s, {-42, 154, 30}, {42, 154, 30}, 12, 13, 0x28a899);
    return s;
}

inline Shape plank()
{
    Shape s;
    for (int i = 0; i < 8; ++i)
    {
        const double y = (i - 3.5) * 33;
        timber(s, {-450, y, 0}, {450, y, 0}, 32, 16, i % 2 ? 0xcd874d : 0xdf9b5d);
    }
    for (double side : {-1., 1.})
    {
        const double x = side * 416;
        timber(s, {x, -131, 8}, {x, 131, 8}, 43, 2, side > 0 ? 0xb1402d : 0x287a73);
        for (double y : {-110., 110.})
            timber(s, {x, y, 9}, {x + side * 10, y, 9}, 10, 2, 0xf2ce84);
    }
    return s;
}

inline Shape fulcrum()
{
    Shape s;
    for (double y : {-144., 144.})
    {
        timber(s, {-104, y, -79}, {104, y, -79}, 27, 17, 0x6e3a28);
        for (double x : {-84., 84.})
            timber(s, {x, y, -75}, {0, y, 0}, 18, 18, 0x92502a);
    }
    timber(s, {0, -163, 0}, {0, 163, 0}, 26, 26, 0x453c38);
    timber(s, {0, -165, 0}, {0, 165, 0}, 14, 14, 0xe3a647);
    return s;
}
} // namespace paddocktoys
