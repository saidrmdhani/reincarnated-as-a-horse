#pragma once
#include "Features/PaddockToys/ToyShapes.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <vector>

namespace toytrials
{
enum class Shelf { Ball = 0, Barrel, Bucket, Apple, Bell, Branch, Ramp, Trampoline };
inline bool canUse(Shelf item, bool heldByCaller, bool worn, bool eaten, bool recovering)
{
    return heldByCaller && !worn && !eaten && !recovering &&
        (item == Shelf::Barrel || item == Shelf::Bucket || item == Shelf::Apple);
}
inline Shelf choice(std::string_view name)
{
    if (name == "Barrel") return Shelf::Barrel;
    if (name == "Bucket") return Shelf::Bucket;
    if (name == "Apple") return Shelf::Apple;
    if (name == "Bell") return Shelf::Bell;
    if (name == "Branch") return Shelf::Branch;
    if (name == "Ramp") return Shelf::Ramp;
    if (name == "Trampoline") return Shelf::Trampoline;
    return Shelf::Ball;
}
inline lowpoly::Vec extent(Shelf k)
{
    switch (k)
    {
    case Shelf::Barrel: return {46,46,60};
    case Shelf::Bucket: return {32,32,34};
    case Shelf::Apple: return {22,22,22};
    case Shelf::Bell: return {30,30,35};
    case Shelf::Branch: return {105,12,12};
    case Shelf::Ramp: return {180,100,12};
    case Shelf::Trampoline: return {120,120,15};
    default: return {85,85,85};
    }
}
inline double bounce(double downSpeed)
{
    return downSpeed > 120. ? std::clamp(downSpeed * .65, 180., 400.) : 0.;
}
// Signed bend is bounded to a readable arc and converges smoothly on release.
inline double branchTarget(double relativeLateralSpeed)
{
    return std::isfinite(relativeLateralSpeed) ? std::clamp(relativeLateralSpeed * .08, -24., 24.) : 0.;
}
inline double branchStep(double current, double target, double dt)
{
    if (!std::isfinite(current) || !std::isfinite(target) || !std::isfinite(dt)) return 0.;
    return std::clamp(current + (target - current) * std::clamp(dt * 8., 0., 1.), -24., 24.);
}
inline lowpoly::Shape branchTip()
{
    lowpoly::Shape s;
    paddocktoys::timber(s,{0,0,0},{105,0,0},13,13,0x715137);
    paddocktoys::timber(s,{15,0,0},{55,25,30},9,9,0x715137);
    return s;
}
inline std::vector<int16_t> bell()
{
    constexpr int Rate = 22050, Count = Rate / 2;
    constexpr double Pi = 3.14159265358979323846;
    std::vector<int16_t> samples(Count);
    for (int i = 0; i < Count; ++i)
    {
        const double t = double(i) / Rate;
        const double envelope = std::min(1., t * 200.) * std::exp(-t * 8.);
        const double tone = .65 * std::sin(2 * Pi * 660 * t) + .25 * std::sin(2 * Pi * 1320 * t);
        samples[i] = int16_t(tone * envelope * 9000.);
    }
    return samples;
}
inline lowpoly::Shape shape(Shelf k)
{
    using namespace lowpoly;
    using paddocktoys::timber;
    Shape s;
    switch (k)
    {
    case Shelf::Barrel:
        tube(s,{0,0,-60},39,{0,0,0},46,12,0,paint(0x9a5b31));
        tube(s,{0,0,0},46,{0,0,60},39,12,0,paint(0xa96936),true);
        for (double z : {-35.,35.}) tube(s,{0,0,z-3},45,{0,0,z+3},45,12,0,paint(0x424342));
        break;
    case Shelf::Bucket:
        tube(s,{0,0,-34},22,{0,0,34},32,12,0,paint(0x8e6546));
        timber(s,{-32,0,30},{0,0,55},4,4,0x404344);
        timber(s,{0,0,55},{32,0,30},4,4,0x404344);
        break;
    case Shelf::Apple:
        tube(s,{0,0,-20},10,{0,0,0},22,12,0,paint(0xb73529));
        tube(s,{0,0,0},22,{0,0,19},12,12,0,paint(0xd34c32),true);
        timber(s,{0,0,17},{2,0,27},4,4,0x654522);
        break;
    case Shelf::Bell:
        tube(s,{0,0,-35},30,{0,0,20},14,12,0,paint(0xc99335),true);
        timber(s,{0,0,20},{0,0,35},8,8,0x614827);
        break;
    case Shelf::Branch:
        timber(s,{-105,0,0},{0,0,0},15,15,0x715137);
        break;
    case Shelf::Ramp:
        timber(s,{-180,0,0},{180,0,0},200,24,0xb77943);
        break;
    case Shelf::Trampoline:
        timber(s,{-120,0,0},{120,0,0},240,20,0x47665e);
        for (double y : {-115.,115.}) timber(s,{-120,y,10},{120,y,10},8,8,0xb6905d);
        break;
    default: break;
    }
    return s;
}
}
