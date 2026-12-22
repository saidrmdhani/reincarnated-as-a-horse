// Writes one moment in George's yard as world-space triangles for preview.py.
//   sample OUT CHORE ACT SECONDS [prop he carries]    names as in Farm.h: sample out.txt Fence Hammer 2.5
#include "Features/George/Farmer.h"
#include "Features/George/FarmProps.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

using namespace george;
using namespace lowpoly;

static const char* const kChoreNames[] = {"Wake", "Feed", "Apples", "Haul", "Fence", "Lunch", "Tidy", "Sleep"};
static const char* const kActNames[] = {"Rest", "Rise", "Look", "Walk", "Take", "Put", "Pour", "Hammer", "Eat", "LieDown", "Wait", "GiveUp"};

int main(int argc, char** argv)
{
    if (argc < 5)
        return std::fprintf(stderr, "usage: sample OUT CHORE ACT SECONDS [prop]\n"), 2;
    State s;
    for (int i = 0; i < kChores; ++i)
        if (!std::strcmp(argv[2], kChoreNames[i]))
            s.chore = Chore(i);
    for (int i = 0; i < kActs; ++i)
        if (!std::strcmp(argv[3], kActNames[i]))
            s.act = Act(i);
    const double now = std::atof(argv[4]);
    if (argc > 5)
        s.carrying = uint8_t(std::atoi(argv[5]));

    // Stand where the chore puts him.
    const Spot atTree{{2010, 40, 0}, 15};
    const Spot spots[kChores] = {kDoorstep, kAtTrough, atTree, kAtFence, kAtFence, kAtStump, kDoorstep, kDoorstep};
    const Spot spot = spots[int(s.chore)];
    const double r = spot.yaw * 3.14159265358979 / 180;
    s.to = s.from = spot.at;
    s.yaw = s.yawFrom = spot.yaw;
    s.gaze = spot.at + Vec{std::cos(r), std::sin(r), 0} * kArm;
    if (s.act == Act::Walk)
        s.from = s.to - Vec{std::cos(r), std::sin(r), 0} * 260;
    if (s.act == Act::Rest)
        s.from = s.to = kCot, s.yaw = s.yawFrom = kLyingYaw;
    if (s.act == Act::Rise)
        s.from = kCot, s.yawFrom = kLyingYaw;
    if (s.act == Act::LieDown)
        s.to = kCot, s.yaw = kLyingYaw;
    s.fed = s.chore != Chore::Feed || s.act == Act::Pour;
    s.mended = s.chore == Chore::Lunch || s.chore == Chore::Tidy || s.chore == Chore::Sleep;
    s.target = s.carrying != kNothing ? s.carrying : s.chore == Chore::Apples ? uint8_t(Apple1) : uint8_t(kNothing);

    std::ofstream out(argv[1]);
    const auto put = [&](const char* group, const Shape& shape, const Placed& p) {
        if (!p.shown)
            return;
        for (const Corner& c : shape)
        {
            const Vec w = p.at + p.turn.turn(c.at * p.size);
            out << group << ' ' << w.x << ' ' << w.y << ' ' << w.z << ' ' << int(c.colour.r) << ' ' << int(c.colour.g) << ' ' << int(c.colour.b) << '\n';
        }
    };
    const auto still = [](Vec at) { return Placed{true, at, {}, 1}; };
    put("yard", props::hut(), still(kHut));
    put("yard", props::cot(), still(kCot));
    put("yard", props::trough(), still(kTrough));
    put("yard", props::tree(), still(kTree));
    put("yard", props::crate(), still(kCrate));
    put("yard", props::fence(), still(kFence));
    put("yard", props::stump(), still(kStump));
    Placed rail = props::railAt(s, now), oats = props::oatsAt(s, now);
    rail.at = kLooseBay + rail.at, oats.at = kTrough + oats.at;
    put("yard", props::rail(), rail);
    put("yard", props::oats(), oats);

    const Vec stands = place(s, now);
    const Quat turn = about({0, 0, 1}, facing(s, now));
    const auto his = [&](Placed p) { return p.at = stands + turn.turn(p.at), p.turn = turn * p.turn, p; };
    const Body body = figure(s, now);
    for (int i = 0; i < kParts; ++i)
        put("george", shape(Part(i)), his(body[i]));
    for (int i = 0; i < kProps; ++i)
        put("prop", props::prop(i), i == s.carrying ? his(carry(s, now)) : still(home(i) + Vec{0, 0, extent(i).z}));
    out << "at " << stands.x << ' ' << stands.y << ' ' << facing(s, now) << '\n';
}
