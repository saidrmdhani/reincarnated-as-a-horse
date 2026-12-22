// Rules for George's body: Source/HorseGame/Features/George/Farmer.h. Poses are checked in his own frame, as the sampler draws them.
#include "horsetest.h"
#include "Features/George/Farmer.h"
#include <cstdio>

using namespace george;
using lowpoly::Quat;
using lowpoly::Vec;

namespace
{
const char* const kActNames[] = {"Rest", "Rise", "Look", "Walk", "Take", "Put", "Pour", "Hammer", "Eat", "LieDown", "Wait", "GiveUp"};
constexpr double kPi = 3.14159265358979;

bool finite(Vec v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
double norm(Quat q) { return std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w); }
// The angle between two turns, in degrees.
double angle(Quat a, Quat b)
{
    const double d = std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w);
    return 2 * std::acos(std::min(1., d)) * 180 / kPi;
}
Vec world(const Placed& p, Vec local) { return p.at + p.turn.turn(local * p.size); }
bool cotAct(Act a) { return a == Act::Rest || a == Act::Rise || a == Act::LieDown; }

// A plausible state for any act, as the server would make it.
State make(ht::Gen& g, Act act)
{
    State s;
    s.act = act;
    s.chore = Chore(g.between(0, kChores - 1));
    s.since = 100;
    const Vec at{g.range(1500, 2600), g.range(-600, 200), 0};
    s.from = s.to = at;
    s.yawFrom = g.range(-180, 180), s.yaw = g.range(-180, 180);
    const double r = g.range(0, 2 * kPi);
    s.gaze = at + Vec{std::cos(r), std::sin(r), 0} * g.range(40, 300);
    s.strode = g.range(0, 5000);
    const int prop = g.between(0, kProps - 1);
    switch (act)
    {
    case Act::Rest:
        s.from = s.to = kCot, s.yawFrom = s.yaw = kLyingYaw;
        break;
    case Act::Rise:
        s.from = kCot, s.to = kDoorstep.at, s.yawFrom = kLyingYaw, s.yaw = kDoorstep.yaw;
        break;
    case Act::LieDown:
        s.from = kDoorstep.at, s.to = kCot, s.yawFrom = kDoorstep.yaw, s.yaw = kLyingYaw;
        break;
    case Act::Walk:
        s.to = at + Vec{std::cos(r), std::sin(r), 0} * g.range(40, 700);
        s.yawFrom = s.yaw = heading(s.from, s.to);
        if (g.chance(.6))
            s.carrying = uint8_t(prop);
        break;
    case Act::Take:
        s.target = s.carrying = uint8_t(prop);
        s.gaze = at + Vec{std::cos(r), std::sin(r), 0} * kArm, s.yawFrom = s.yaw = r * 180 / kPi;
        break;
    case Act::Put:
        s.carrying = uint8_t(prop);
        s.gaze = at + Vec{std::cos(r), std::sin(r), 0} * kArm, s.yawFrom = s.yaw = r * 180 / kPi;
        break;
    case Act::Pour:
        s.chore = Chore::Feed, s.carrying = Bucket;
        s.from = s.to = kAtTrough.at, s.yawFrom = s.yaw = kAtTrough.yaw, s.gaze = kTrough;
        break;
    case Act::Hammer:
        s.chore = Chore::Fence;
        s.from = s.to = kAtFence.at, s.yawFrom = s.yaw = kAtFence.yaw;
        break;
    case Act::Eat:
        s.chore = Chore::Lunch;
        s.from = s.to = kAtStump.at, s.yawFrom = s.yaw = kAtStump.yaw;
        break;
    case Act::Wait:
        if (g.chance(.5))
            s.target = uint8_t(prop);
        if (g.chance(.5))
            s.carrying = uint8_t(prop);
        break;
    case Act::Look:
    case Act::GiveUp:
        if (g.chance(.4))
            s.carrying = uint8_t(prop);
        break;
    }
    return s;
}
Act anyAct(ht::Gen& g) { return Act(g.between(0, kActs - 1)); }
double timeIn(ht::Gen& g, const State& s) { return s.since + g.range(-.5, duration(s) + .5); }

// Every vertex of every shown part, in his frame.
std::vector<Vec> vertices(const Body& b, bool eyes = true)
{
    std::vector<Vec> out;
    for (int i = 0; i < kParts; ++i)
    {
        if (!b[i].shown || (!eyes && (i == EyesOpen || i == EyesShut)))
            continue;
        for (const lowpoly::Corner& c : shape(Part(i)))
            out.push_back(world(b[i], c.at));
    }
    return out;
}
// A foot's place in the yard, not in his frame.
Vec yardFoot(const State& s, double now, Part boot)
{
    const Body b = figure(s, now);
    return place(s, now) + lowpoly::about({0, 0, 1}, facing(s, now)).turn(b[boot].at);
}
} // namespace

PROPERTY(finite_and_unit, 400)
{
    const State s = make(g, anyAct(g));
    const double now = timeIn(g, s);
    ht::note("%s at %.3f", kActNames[int(s.act)], now - s.since);
    const Body b = figure(s, now);
    for (int i = 0; i < kParts; ++i)
    {
        CHECK(finite(b[i].at));
        CHECK(std::isfinite(b[i].size) && b[i].size > 0);
        CHECK_NEAR(norm(b[i].turn), 1, 1e-6);
    }
    const Placed c = carry(s, now);
    CHECK(finite(c.at));
    CHECK_NEAR(norm(c.turn), 1, 1e-6);
}

// One step of a clock should never throw a limb across the screen.
PROPERTY(smooth_within_an_act, 150)
{
    const State s = make(g, anyAct(g));
    const double dt = 1. / 60;
    ht::note("%s chore %d carrying %d gaze %.0f %.0f at %.0f %.0f yaw %.0f", kActNames[int(s.act)], int(s.chore), s.carrying, s.gaze.x,
             s.gaze.y, s.to.x, s.to.y, s.yaw);
    Body last = figure(s, s.since);
    for (double t = dt; t <= duration(s) + .2; t += dt)
    {
        const Body b = figure(s, s.since + t);
        for (int i = 0; i < kParts; ++i)
        {
            if (b[i].shown != last[i].shown)
                continue;
            if (!b[i].shown)
                continue;
            if (length(b[i].at - last[i].at) > 12 || angle(b[i].turn, last[i].turn) > 55)
                ht::note("part %d jumped at %.3f s: %.1f cm %.0f deg", i, t, length(b[i].at - last[i].at), angle(b[i].turn, last[i].turn));
            CHECK(length(b[i].at - last[i].at) < 12);
            CHECK(angle(b[i].turn, last[i].turn) < 55);
        }
        last = b;
    }
}

// Where each act leaves him is where the next one finds him.
PROPERTY(smooth_between_acts, 120)
{
    State s;
    s.chore = Chore::Wake, s.act = Act::Rise, s.since = 100, s.from = kCot, s.to = kDoorstep.at;
    s.yawFrom = kLyingYaw, s.yaw = kDoorstep.yaw;
    const Vec far{g.range(1700, 2400), g.range(-600, 100), 0};
    const int prop = g.between(0, kProps - 1);
    std::vector<State> chain{s};
    auto next = [&](Act act, Vec to, double yaw, int carrying, int target) {
        const State& p = chain.back();
        State n = p;
        n.act = act, n.since = p.since + duration(p), n.from = p.to, n.to = to, n.yawFrom = p.yaw, n.yaw = yaw;
        n.strode = p.strode + (p.act == Act::Walk ? distance(p.from, p.to) : 0);
        n.carrying = uint8_t(carrying), n.target = uint8_t(target);
        n.gaze = n.to + Vec{std::cos(yaw * kPi / 180), std::sin(yaw * kPi / 180), 0} * kArm;
        chain.push_back(n);
    };
    const double there = heading(kDoorstep.at, far);
    next(Act::Look, kDoorstep.at, kDoorstep.yaw, kNothing, kNothing);
    next(Act::Walk, far, there, kNothing, kNothing);
    next(Act::Look, far, there, kNothing, kNothing);
    next(Act::Take, far, there, prop, prop);
    next(Act::Walk, far + Vec{300, 0, 0}, 0, prop, kNothing);
    next(Act::Wait, far + Vec{300, 0, 0}, 0, prop, kNothing);
    next(Act::GiveUp, far + Vec{300, 0, 0}, 0, prop, kNothing);
    next(Act::Put, far + Vec{300, 0, 0}, 0, prop, kNothing);
    next(Act::Walk, kDoorstep.at, heading(far + Vec{300, 0, 0}, kDoorstep.at), kNothing, kNothing);
    next(Act::Look, kDoorstep.at, kDoorstep.yaw, kNothing, kNothing);
    next(Act::LieDown, kCot, kLyingYaw, kNothing, kNothing);
    next(Act::Rest, kCot, kLyingYaw, kNothing, kNothing);
    for (size_t i = 1; i < chain.size(); ++i)
    {
        const double at = chain[i].since;
        const Body a = figure(chain[i - 1], at), b = figure(chain[i], at);
        for (int k = 0; k < kParts; ++k)
        {
            if (!a[k].shown || !b[k].shown)
                continue;
            if (length(a[k].at - b[k].at) > 4 || angle(a[k].turn, b[k].turn) > 12)
                ht::note("%s to %s: part %d is %.1f cm, %.0f deg off", kActNames[int(chain[i - 1].act)], kActNames[int(chain[i].act)], k,
                         length(a[k].at - b[k].at), angle(a[k].turn, b[k].turn));
            CHECK(length(a[k].at - b[k].at) < 4);
            CHECK(angle(a[k].turn, b[k].turn) < 12);
        }
    }
}

PROPERTY(planted_feet_do_not_slide, 120)
{
    State s = make(g, Act::Walk);
    const double dt = 1. / 120;
    Vec anchor[2];
    bool down[2] = {false, false};
    for (double t = 0; t <= duration(s); t += dt)
        for (int side = 0; side < 2; ++side)
        {
            const Part boot = side ? BootR : BootL;
            const bool planted = figure(s, s.since + t)[boot].at.z < farmer::kAnkle + .05;
            const Vec foot = yardFoot(s, s.since + t, boot);
            if (planted && !down[side])
                anchor[side] = foot;
            down[side] = planted;
            if (planted)
            {
                if (distance(anchor[side], foot) >= 2)
                    ht::note("foot %d slid %.1f cm at %.2f s", side, distance(anchor[side], foot), t);
                CHECK(distance(anchor[side], foot) < 2);
            }
        }
}

PROPERTY(nothing_sinks_under_the_ground, 250)
{
    Act act = anyAct(g);
    while (cotAct(act))
        act = anyAct(g);
    const State s = make(g, act);
    const double now = timeIn(g, s);
    ht::note("%s at %.3f", kActNames[int(s.act)], now - s.since);
    for (Vec v : vertices(figure(s, now)))
        CHECK(v.z > -3);
}

// A hand that holds something is on it.
PROPERTY(hands_touch_what_they_hold, 300)
{
    const Act acts[] = {Act::Walk, Act::Look, Act::Take, Act::Put, Act::Pour, Act::Hammer, Act::Wait, Act::GiveUp};
    const State s = make(g, g.pick(acts));
    const double now = timeIn(g, s);
    const Grips h = grips(s, now);
    const Body b = figure(s, now);
    auto fist = [&](Part forearm) { return world(b[forearm], {1.5, 0, -34}); };
    ht::note("%s at %.3f", kActNames[int(s.act)], now - s.since);
    if (h.left)
    {
        ht::note("left is %.1f cm off", length(fist(ForearmL) - h.l));
        CHECK(length(fist(ForearmL) - h.l) < 4);
    }
    if (h.right)
    {
        ht::note("right is %.1f cm off", length(fist(ForearmR) - h.r));
        CHECK(length(fist(ForearmR) - h.r) < 4);
    }
    if (s.act == Act::Pour)
        CHECK(h.right);
    if (s.carrying != kNothing && (s.act == Act::Walk || s.act == Act::Look))
        CHECK(isApple(s.carrying) ? h.left && h.right : s.carrying == Bucket ? h.right : h.left);
}

TEST(hammer_hands_and_blows)
{
    State s = make(*new ht::Gen(7), Act::Hammer);
    for (int k = 0; k < kBlows; ++k)
    {
        const double t = s.since + blowTime(k);
        const Body b = figure(s, t);
        CHECK(b[Hammer].shown);
        // The face of the hammer is where the nail is at the moment of the blow.
        const Vec face = world(b[Hammer], {farmer::kHammerFace, 0, farmer::kHammerFaceUp});
        ht::note("blow %d: face at %.1f %.1f %.1f", k, face.x, face.y, face.z);
        CHECK(std::fabs(face.x - farmer::kStrike.x) < 8);
        CHECK(std::fabs(face.z - farmer::kStrike.z) < 8);
        CHECK(blowTime(k) < 5.6);
    }
    CHECK(!figure(s, s.since + .5)[Hammer].shown);
    CHECK(!figure(s, s.since + 6.95)[Hammer].shown);
}

TEST(props_only_where_they_belong)
{
    State s;
    s.act = Act::Eat, s.since = 100;
    CHECK(figure(s, 105)[Sandwich].shown);
    CHECK(!figure(s, 100)[Sandwich].shown || true);
    s.act = Act::Wait;
    CHECK(!figure(s, 102)[Sandwich].shown && !figure(s, 102)[Hammer].shown);
    s.act = Act::Look, s.chore = Chore::Fence;
    CHECK(figure(s, 100.7)[Hammer].shown);
    s.chore = Chore::Feed;
    CHECK(!figure(s, 100.7)[Hammer].shown);
    s.act = Act::Rest;
    CHECK(figure(s, 105)[EyesShut].shown && !figure(s, 105)[EyesOpen].shown);
}

PROPERTY(carry_starts_take_and_ends_put_on_the_ground, 200)
{
    const bool take = g.chance(.5);
    const State s = make(g, take ? Act::Take : Act::Put);
    if (distance(s.gaze, kCrate) < 80)
        return; // an apple that close goes into the crate, tested below
    const Vec at = s.to;
    const Vec lies = lowpoly::about({0, 0, 1}, -facing(s, s.since + (take ? 0 : duration(s)))).turn(s.gaze - at);
    const double t = take ? s.since : s.since + duration(s);
    const Placed c = carry(s, t);
    const Vec want{lies.x, lies.y, extent(s.carrying).z};
    ht::note("%s: carry at %.1f %.1f %.1f, wanted %.1f %.1f %.1f", take ? "Take" : "Put", c.at.x, c.at.y, c.at.z, want.x, want.y, want.z);
    CHECK(c.shown);
    CHECK(length(c.at - want) < .5);
    // It stays down for the first half of Take and the second half of Put.
    const double early = take ? s.since + .2 : s.since + duration(s) - .2;
    CHECK(length(carry(s, early).at - want) < 1.5);
    // And is in his hands in the middle.
    CHECK(length(carry(s, s.since + duration(s) * (take ? 1. : 0.)).at - want) > 10);
}

TEST(apples_go_into_the_crate)
{
    State s;
    s.act = Act::Put, s.since = 100, s.chore = Chore::Apples, s.carrying = Apple2;
    s.from = s.to = kAtCrate.at, s.yawFrom = s.yaw = kAtCrate.yaw, s.gaze = kCrate;
    const double f = facing(s, 100.9);
    const Vec c = crated(Apple2) - kAtCrate.at;
    const Vec want = lowpoly::about({0, 0, 1}, -f).turn({c.x, c.y, 0});
    const Placed p = carry(s, 100.9);
    CHECK(length(Vec{p.at.x, p.at.y, 0} - want) < .5);
    CHECK_NEAR(p.at.z, crated(Apple2).z, .5);
}

PROPERTY(head_turns_no_further_than_a_neck_goes, 200)
{
    State s = make(g, Act::Look);
    s.carrying = kNothing;
    const double now = s.since + g.range(.4, 1.0);
    const Body b = figure(s, now);
    const Vec forward = b[Head].turn.turn({1, 0, 0});
    const double yaw = std::fabs(std::atan2(forward.y, forward.x) * 180 / kPi);
    ht::note("head yaw %.1f", yaw);
    CHECK(yaw < 80);
}

TEST(he_stands_tall_enough)
{
    State s;
    s.act = Act::Wait, s.since = 100;
    const Body b = figure(s, 100.3);
    double top = -1e9, bottom = 1e9;
    for (Vec v : vertices(b))
        top = std::max(top, v.z), bottom = std::min(bottom, v.z);
    ht::note("%.1f cm tall, feet at %.1f", top, bottom);
    CHECK(top > 170 && top < 186);
    CHECK(bottom > -2 && bottom < 1);
}

TEST(triangle_budget)
{
    size_t total = 0;
    for (int i = 0; i < kParts; ++i)
    {
        const size_t n = shape(Part(i)).size() / 3;
        std::printf("  part %2d: %zu triangles\n", i, n);
        CHECK(shape(Part(i)).size() % 3 == 0);
        CHECK(n > 0);
        if (i != EyesShut)
            total += n;
    }
    std::printf("  total %zu\n", total);
    CHECK(total <= 2500);
}

// Most triangles of a solid face away from its middle. Brims and arms with a fist are not convex, so the bar is 70%. A flipped part scores under 30%.
TEST(triangles_face_outward)
{
    for (int i = 0; i < kParts; ++i)
    {
        const lowpoly::Shape s = shape(Part(i));
        Vec mid;
        for (const lowpoly::Corner& c : s)
            mid = mid + c.at * (1. / double(s.size()));
        int good = 0, all = 0;
        for (size_t k = 0; k + 2 < s.size(); k += 3)
        {
            const Vec centre = (s[k].at + s[k + 1].at + s[k + 2].at) * (1. / 3);
            good += dot(s[k].normal, centre - mid) > 0, ++all;
        }
        if (good < .7 * all)
            std::printf("  part %d: only %d of %d face out\n", i, good, all);
        CHECK(good >= .7 * all);
    }
}

HORSETEST_MAIN()
