#pragma once
#include "Foundation/LowPoly.h"

namespace toytrials
{
constexpr double BallRadius = 85.;
inline lowpoly::Shape ball()
{
    using namespace lowpoly;
    Shape s;
    constexpr int Segments = 16, Bands = 8;
    constexpr double Pi = 3.14159265358979323846;
    auto point = [](int band, int segment)
    {
        const double latitude = -Pi / 2 + Pi * band / Bands;
        const double angle = 2 * Pi * segment / Segments;
        return Vec{BallRadius * std::cos(latitude) * std::cos(angle),
                   BallRadius * std::cos(latitude) * std::sin(angle), BallRadius * std::sin(latitude)};
    };
    for (int b = 0; b < Bands; ++b)
        for (int i = 0; i < Segments; ++i)
        {
            const auto colour = paint(i % 4 < 2 ? 0xbd6742 : 0xe5b361);
            if (b > 0)
                outward(s, point(b, i), point(b, i + 1), point(b + 1, i), {}, colour);
            if (b < Bands - 1)
                outward(s, point(b, i + 1), point(b + 1, i + 1), point(b + 1, i), {}, colour);
        }
    return s;
}
}
