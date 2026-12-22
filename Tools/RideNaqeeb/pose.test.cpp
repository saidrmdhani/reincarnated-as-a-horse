// How Naqeeb carries 500 kg, checked natively on the real clips, physics and pose code.
//   Tools/check RideNaqeeb
#include "horsetest.h"
#include "ridesim.h"

namespace
{
using namespace ride;
constexpr double kFrame = 1 / 120.;

Vec toe(const sim::Horse& h, int leg) { return h.frame.out(toeOf(h.pose, leg)); }
double croup(const sim::Horse& h) { return h.pose.at[Pelvis].z; }

sim::Horse galloping(double dt = kFrame, double relay = 0)
{
    sim::Horse h;
    h.relay = relay;
    for (double t = 0; t < 2.2; t += dt)
        h.tick(dt, {1, 0, 3});
    return h;
}

// Rides at random: gaits, stops, turns and reversals, as a player would.
struct Restless
{
    ht::Gen& g;
    sim::Rider rider;
    double left = 0;
    double deep = 0;

    sim::Rider step(double dt)
    {
        if ((left -= dt) <= 0)
        {
            deep = g.chance(.3) ? g.range(0, 35) : 0;
            left = g.range(.15, 1.6);
            rider.forward = g.chance(.7) ? 1 : 0;
            rider.gait = g.between(0, 3);
            rider.heading += g.chance(.5) ? g.range(-170, 170) : 0;
        }
        return rider;
    }
};
} // namespace

// A hoof on the ground carries weight, so it stays on its spot while the body travels over it.
PROPERTY(plantedHoovesHoldTheirSpot, 60)
{
    const double dt = 1 / g.range(45, 165);
    Restless player{g, {}, 0};
    sim::Horse h;
    Vec was[kLegs];
    Hoof before[kLegs];
    int held = 0, slid = 0;
    double worst = 0;
    for (double t = 0; t < 8; t += dt)
    {
        h.tick(dt, player.step(dt));
        h.deep = player.deep;
        for (int i = 0; i < kLegs; ++i)
        {
            const Hoof& hoof = h.motion.legs.hooves[i];
            const Vec now = toe(h, i);
            if (t > .3 && hoof.planted && before[i].planted && hoof.steps == before[i].steps && hoof.slip == 0 && before[i].slip == 0)
            {
                const double moved = length(now - was[i]);
                ++held;
                slid += moved > .35;
                worst = std::max(worst, moved);
            }
            was[i] = now;
            before[i] = hoof;
        }
    }
    ht::note("%.0f FPS: %d of %d planted frames slid, worst %.2f cm", 1 / dt, slid, held, worst);
    CHECK(held > 300);
    // A slow machine lifts a pulled hoof a frame late, and its frames are long.
    CHECK(slid < held * (.05 + 3 * std::max(0., dt - 1 / 80.)));
}

// A leg pulled out straight by a spin or a halt steps at once. It must not tow its hoof along the ground.
TEST(noLegTowsItsHoof)
{
    int towed = 0;
    for (int ride = 0; ride < 24; ++ride)
    {
        ht::Gen g(ride * 7919 + 13);
        Restless player{g, {}, 0};
        sim::Horse h;
        Vec was[kLegs];
        Hoof before[kLegs];
        int run[kLegs] = {};
        for (double t = 0; t < 12; t += kFrame)
        {
            h.tick(kFrame, player.step(kFrame));
            for (int i = 0; i < kLegs; ++i)
            {
                const Hoof& hoof = h.motion.legs.hooves[i];
                const Vec now = toe(h, i);
                const bool stood = t > .3 && hoof.planted && before[i].planted && hoof.steps == before[i].steps && hoof.slip == 0 && before[i].slip == 0;
                run[i] = stood && length(now - was[i]) > .35 ? run[i] + 1 : 0;
                towed += run[i] > 5;
                was[i] = now;
                before[i] = hoof;
            }
        }
    }
    ht::note("hooves were towed for %d frames in 288 s of riding", towed);
    CHECK(towed < 60);
}

// The belly dance and other slices borrow the whole body and pose it as if it stood on level ground.
// No hoof skids when they take it or give it back, and the hooves stay on the real ground throughout.
PROPERTY(aBorrowedBodyKeepsItsHooves, 60)
{
    const double dt = 1 / g.range(35, 144), tilt = g.range(-.16, .16), across = g.range(-.1, .1);
    sim::Horse h;
    h.gap = g.range(0, 2.4);
    h.ground = [=](double x, double y) { return x * tilt + y * across; };
    const int gait = g.between(0, 3);
    for (double t = 0; t < 2; t += dt)
        h.tick(dt, {1, 0, gait});
    for (double t = g.range(2.5, 6); t > 0; t -= dt)
        h.tick(dt, {});
    auto high = [&](int i) { return toe(h, i).z - h.ground(toe(h, i).x, toe(h, i).y); };
    for (const bool lent : {true, false})
    {
        h.lent = lent;
        for (int i = 0; i < kLegs; ++i)
            ht::note("%s with hoof %d %.2f cm up", lent ? "taken" : "given back", i, high(i));
        double skid[kLegs] = {};
        for (double t = 0; t < (lent ? 2 : .4); t += dt)
        {
            Vec before[kLegs];
            double low[kLegs];
            for (int i = 0; i < kLegs; ++i)
                before[i] = toe(h, i), low[i] = high(i);
            h.tick(dt, {});
            for (int i = 0; i < kLegs; ++i)
            {
                if (std::max(low[i], high(i)) < kSole + 1)
                    skid[i] += flat(toe(h, i) - before[i]);
                CHECK(high(i) > kSole - .6);
                if (lent && t > .4)
                    CHECK(high(i) < kSole + .6);
            }
        }
        for (int i = 0; i < kLegs; ++i)
        {
            ht::note("hoof %d skids %.2f cm and stands %.2f cm up", i, skid[i], high(i));
            CHECK(skid[i] < 1.2);
        }
    }
}

// Letting go at a gallop: brace, sit, reach, then stand up again and breathe.
TEST(aStopRollsTheWeightOntoTheHaunches)
{
    sim::Horse h = galloping();
    const double level = croup(h), neck = h.pose.at[Poll].z;
    double low = level, high = neck, sat = 0, under = 1e9;
    for (double t = 0; t < .9; t += kFrame)
    {
        h.tick(kFrame, {0, 0, 3});
        low = std::min(low, croup(h));
        high = std::max(high, h.pose.at[Poll].z);
        sat = std::max(sat, h.carriage.sit);
        if (h.carriage.braking)
            under = std::min(under, toeOf(h.pose, HindL).x);
    }
    ht::note("the croup drops %.1f cm, the poll rises %.1f cm, sit %.2f, hind toe %.0f", level - low, high - neck, sat, under);
    CHECK(sat > .7);
    CHECK(level - low > 14);
    CHECK(high - neck > 12);
    CHECK(under < 25);
    // Within a second and a half of standing still, the horse has settled.
    for (double t = 0; t < 1.5; t += kFrame)
        h.tick(kFrame, {0, 0, 3});
    CHECK(std::fabs(h.carriage.sit) < .02);
    CHECK(std::fabs(croup(h) - restPose().at[Pelvis].z) < 3);
}

// The horse answers in the first frames, before the brace is complete.
TEST(theBraceStartsAtOnce)
{
    sim::Horse h = galloping();
    for (int i = 0; i < 12; ++i)
        h.tick(kFrame, {0, 0, 3});
    ht::note("sit %.2f after a tenth of a second", h.carriage.sit);
    CHECK(h.carriage.braking);
    CHECK(h.carriage.sit > .2);
}

// A stop looks like the same stop whether the horse is one's own or arrives over the network.
PROPERTY(friendsSeeTheSameStop, 40)
{
    const double relay = 1 / g.range(20, 60), dt = 1 / g.range(60, 144);
    sim::Horse h = galloping(dt, relay);
    double sat = 0;
    int changes = 0;
    double last = h.carriage.decel, jump = 0; // cm/s^3
    bool braking = h.carriage.braking;
    CHECK(!braking);
    for (double t = 0; t < 1.4; t += dt)
    {
        h.tick(dt, {0, 0, 3});
        changes += h.carriage.braking != braking;
        braking = h.carriage.braking;
        sat = std::max(sat, h.carriage.sit);
        jump = std::max(jump, std::fabs(h.carriage.decel - last) / dt);
        last = h.carriage.decel;
    }
    ht::note("updates at %.0f Hz drawn at %.0f FPS: sit %.2f, braking changed %d times, force jumps %.0f", 1 / relay, 1 / dt, sat, changes, jump);
    CHECK(sat > .6 && sat < 1.3);
    CHECK(changes == 2);
    CHECK(jump < 100000);
}

// The pose is a movement, never a jump cut. The rider can flick from one heading to the opposite one, but
// the trunk and head are swung round with their weight.
PROPERTY(nothingPops, 60)
{
    Restless player{g, {}, 0};
    sim::Horse h;
    h.tick(kFrame, {});
    std::array<Vec, kBones> last{}, now{}, before{};
    for (int f = 0; f < 960; ++f)
    {
        h.tick(kFrame, player.step(kFrame));
        for (int i = Pelvis; i <= EarR; ++i)
        {
            now[i] = h.frame.out(h.pose.at[i]) - h.at;
            const double jolt = length(now[i] - last[i] * 2 + before[i]), most = i <= Chest ? 4.2 : i < EarL ? 7.2 : 8;
            if (f > 2 && jolt > most)
                ht::note("%s jolts %.1f cm after %.2f s", kName[i], jolt, f * kFrame);
            CHECK(f <= 2 || jolt <= most);
        }
        before = last;
        last = now;
    }
}

// The ride looks the same on a slow machine and a fast one.
PROPERTY(theFrameRateDoesNotChangeTheRide, 20)
{
    const double rate = g.range(40, 90), heading = g.range(-120, 120);
    const int gait = g.between(1, 3);
    auto ride = [&](double dt) {
        std::array<double, 4> seen{};
        sim::Horse h;
        for (double t = 0; t < 4; t += dt)
        {
            h.tick(dt, {t < 2.2 ? 1. : 0., t < 1.2 ? 0 : heading, gait});
            seen[0] = std::max(seen[0], h.carriage.sit);
            seen[1] = std::max(seen[1], std::fabs(h.carriage.bank));
            seen[2] = std::max(seen[2], std::fabs(h.carriage.hips));
            seen[3] = std::max(seen[3], std::fabs(h.carriage.neck));
        }
        return seen;
    };
    const auto slow = ride(1 / rate), fast = ride(1 / 240.);
    ht::note("gait %d, %.0f FPS: sit %.2f/%.2f bank %.1f/%.1f hips %.1f/%.1f neck %.1f/%.1f", gait, rate, slow[0], fast[0], slow[1],
             fast[1], slow[2], fast[2], slow[3], fast[3]);
    CHECK(std::fabs(slow[0] - fast[0]) < .16);
    CHECK(std::fabs(slow[1] - fast[1]) < 2);
    CHECK(std::fabs(slow[2] - fast[2]) < 3);
    CHECK(std::fabs(slow[3] - fast[3]) < 3);
}

// A turn leans the horse into the pull, by speed and by how tight it is.
TEST(theBankFollowsSpeedAndCurve)
{
    auto lean = [](int gait, double turn) {
        sim::Horse h;
        double heading = 0, most = 0;
        for (double t = 0; t < 3; t += kFrame)
        {
            if (t > 1.6)
                heading += turn * kFrame;
            h.tick(kFrame, {1, heading, gait});
            if (t > 1.6)
                most = std::max(most, -h.carriage.bank);
        }
        return most;
    };
    const double easy = lean(3, 40), tight = lean(3, 90), slow = lean(1, 90);
    ht::note("gallop %.1f and %.1f degrees, trot %.1f", easy, tight, slow);
    CHECK(tight > easy + 1.5);
    CHECK(tight > slow + 1.5);
    CHECK(easy > 1);
    CHECK(tight < 15);
}

// The head leads a turn, the forehand follows, and the haunches trail.
TEST(theHeadLeadsTheTurn)
{
    sim::Horse h;
    for (double t = 0; t < 1.5; t += kFrame)
        h.tick(kFrame, {1, 0, 2});
    for (int i = 0; i < 12; ++i)
        h.tick(kFrame, {1, 90, 2});
    ht::note("head %.1f, forehand %.1f, haunches %.1f", h.carriage.headYaw, h.carriage.chest, h.carriage.hips);
    CHECK(h.carriage.headYaw > h.carriage.chest + 8);
    CHECK(h.carriage.hips < h.carriage.chest - 2);
    CHECK(h.carriage.chest < 0);
    for (int i = 0; i < 12; ++i)
        h.tick(kFrame, {1, 90, 2});
    CHECK(h.carriage.headYaw > 10);
}

// Tail and mane keep moving after the horse has stopped, then come to rest.
TEST(theHairFollowsThroughAndSettles)
{
    sim::Horse h = galloping();
    for (double t = 0; t < .75; t += kFrame)
        h.tick(kFrame, {0, 0, 3});
    CHECK(flat(h.velocity) < 1);
    auto motion = [&](double seconds) {
        double tail = 0, mane = 0;
        for (double t = 0; t < seconds; t += kFrame)
        {
            const Vec a = h.pose.at[Tail5];
            const Quat m = h.motion.mane.turn[3];
            h.tick(kFrame, {0, 0, 3});
            tail = std::max(tail, length(h.pose.at[Tail5] - a) / kFrame);
            mane = std::max(mane, length(h.motion.mane.turn[3].turn({20, 0, 0}) - m.turn({20, 0, 0})) / kFrame);
        }
        return std::pair{tail, mane};
    };
    const auto early = motion(.4);
    motion(3);
    const auto late = motion(.5);
    ht::note("tail %.0f then %.0f cm/s, mane %.0f then %.0f cm/s", early.first, late.first, early.second, late.second);
    CHECK(early.first > 25);
    CHECK(late.first < early.first * .6);
    CHECK(late.second < 40);
}

// From the rider's camera the tail streams in one long shape. It never cracks up at the lens and folds into a wad.
PROPERTY(theTailStreamsBehindTheRide, 30)
{
    const double dt = 1 / g.range(35, 144);
    sim::Horse h;
    h.wind = {g.range(-250, 250), g.range(-250, 250), 0};
    const sim::Rider rider{1, 0, g.between(1, 3)};
    for (double t = 0; t < 4; t += dt)
        h.tick(dt, rider);
    const Vec eye{548, 0, 285};
    double least = 180, low = 90, high = -90, still = 90, wave = -90;
    for (double t = 0; t < 3; t += dt)
    {
        h.tick(dt, rider);
        const Vec root = h.pose.at[Tail1], hair = h.pose.at[Tail5] - root, end = h.pose.at[Tail5] - h.pose.at[Tail4];
        still = std::min(still, std::atan2(-end.z, flat(end)) * 180 / kPi);
        wave = std::max(wave, std::atan2(-end.z, flat(end)) * 180 / kPi);
        least = std::min(least, std::acos(dot(unit(hair), unit(eye - root))) * 180 / kPi);
        const double drop = std::atan2(-hair.z, flat(hair)) * 180 / kPi;
        low = std::min(low, drop);
        high = std::max(high, drop);
    }
    ht::note("gait %d: %.0f degrees off the lens, hangs between %.0f and %.0f", rider.gait, least, low, high);
    CHECK(least > 40);
    CHECK(high - low < 20);
    CHECK(wave - still > 4);
}

// Wild riding never throws the tail through the ground or folds the mane over.
PROPERTY(theHairStaysOnTheHorse, 40)
{
    const double dt = 1 / g.range(35, 144);
    Restless player{g, {}, 0};
    sim::Horse h;
    h.wind = {g.range(-700, 700), g.range(-700, 700), 0};
    for (double t = 0; t < 6; t += dt)
    {
        h.tick(dt, player.step(dt));
        h.deep = player.deep;
        for (int i = Tail2; i <= Tail5; ++i)
        {
            CHECK(std::isfinite(h.pose.at[i].x) && std::isfinite(h.pose.at[i].z));
            CHECK(h.pose.at[i].z > 0);
            CHECK(length(h.pose.at[i] - h.pose.at[Tail1]) < 130);
        }
        const Vec tip = h.pose.at[Tail5] + h.pose.turn[Tail5].turn(Vec{129.78, 0, 22.22} - restPose().at[Tail5]);
        ht::note("the tip hangs %.1f cm up", tip.z);
        CHECK(tip.z > 2);
        for (const Quat& q : h.motion.mane.turn)
            CHECK(std::isfinite(q.w) && std::isfinite(q.x));
    }
}

// Standing in an empty field, the horse breathes, listens, looks about and shifts its weight.
TEST(aStandingHorseIsNeverStill)
{
    sim::Horse h;
    std::array<double, 8> low, high;
    low.fill(1e9);
    high.fill(-1e9);
    int steps = 0;
    double dull = 0, longest = 0;
    Pose before;
    for (double t = 0; t < 90; t += kFrame)
    {
        h.tick(kFrame, {});
        if (t < 2)
        {
            before = h.pose;
            continue;
        }
        const Carriage& c = h.carriage;
        const double now[] = {c.earTurn[0], c.earTurn[1], c.headYaw, c.neck, c.barrel, c.sway, c.restHind, c.swish};
        for (int i = 0; i < 8; ++i)
        {
            low[i] = std::min(low[i], now[i]);
            high[i] = std::max(high[i], now[i]);
        }
        const double stir = length(h.pose.at[EarL] - before.at[EarL]) + length(h.pose.at[Tail5] - before.at[Tail5]) + length(h.pose.at[Chest] - before.at[Chest]);
        dull = stir < .002 ? dull + kFrame : 0;
        longest = std::max(longest, dull);
        before = h.pose;
    }
    for (const Hoof& hoof : h.motion.legs.hooves)
        steps += hoof.steps;
    ht::note("ears %.0f and %.0f, head %.0f, neck %.1f, ribs %.3f, sway %.1f, rest %.1f, swish %.0f; %d steps; still for %.2f s",
             high[0] - low[0], high[1] - low[1], high[2] - low[2], high[3] - low[3], high[4] - low[4], high[5] - low[5], high[6] - low[6],
             high[7] - low[7], steps, longest);
    CHECK(high[0] - low[0] > 15 && high[1] - low[1] > 15);
    CHECK(high[2] - low[2] > 8);
    CHECK(high[4] - low[4] > .015);
    CHECK(high[5] - low[5] > 2);
    CHECK(high[6] - low[6] > .8);
    CHECK(high[7] - low[7] > 10);
    CHECK(steps < 60);
    CHECK(longest < .3);
}

// Something stirs to one side: the ear on that side goes first, the head follows, and then he lets it go.
PROPERTY(theEarsGoToASoundAndTheHeadFollows, 30)
{
    const double side = g.chance(.5) ? 1 : -1, dt = 1 / g.range(40, 150);
    Ride r;
    r.dt = dt;
    r.seed = uint32_t(g.between(1, 9999));
    r.heard = side * g.range(45, 140);
    Body heeds, calm;
    const int ear = side > 0 ? 1 : 0;
    double earAt = -1, headAt = -1, most = 0, last = 0, step = 0;
    for (double t = 0; t < 9; t += dt)
    {
        r.clock = 40 + t;
        r.alarm = 0;
        const Carriage c = calm.step(r);
        r.alarm = t < 3 ? 0 : t < 4.4 ? 1 : std::exp(-2.5 * (t - 4.4));
        const Carriage d = heeds.step(r);
        const double head = side * (d.headYaw - c.headYaw);
        if (t > 3 && earAt < 0 && side * d.earTurn[ear] > 20)
            earAt = t - 3;
        if (t > 3 && headAt < 0 && side * d.headYaw > 12)
            headAt = t - 3;
        most = std::max(most, side * d.headYaw);
        step = std::max(step, std::fabs(d.headYaw - last) / dt);
        last = d.headYaw;
        if (t > 8.5)
            CHECK(std::fabs(head) < 1);
    }
    ht::note("ear after %.2f s, head after %.2f s and round to %.0f at %.0f a second", earAt, headAt, most, step);
    CHECK(earAt >= 0 && earAt < .2);
    CHECK(headAt >= 0 && headAt < .35);
    CHECK(most > 12 && most < 60);
    CHECK(step < 520);
}

// On a hill every planted hoof meets the slope, and the body pitches with it.
PROPERTY(hoovesFindTheSlope, 30)
{
    const double rise = g.range(-.3, .3), roll = g.range(-.2, .2);
    sim::Horse h;
    h.ground = [=](double x, double y) { return x * rise + y * roll; };
    for (double t = 0; t < 3; t += kFrame)
        h.tick(kFrame, {t < 1.5 ? 1. : 0., 0, 0});
    for (int i = 0; i < kLegs; ++i)
    {
        const Hoof& hoof = h.motion.legs.hooves[i];
        const Vec at = toe(h, i);
        ht::note("rise %.2f roll %.2f: hoof %d is %.2f cm off the ground", rise, roll, i, at.z - kSole - h.ground(at.x, at.y));
        if (hoof.planted)
            CHECK(std::fabs(at.z - kSole - h.ground(at.x, at.y)) < 1.2);
    }
    CHECK(std::fabs(h.carriage.pitch - std::atan(rise) * 180 / kPi) < 1.5);
}

// Water drags at the legs, so the horse picks its hooves up and sets them down as firmly as ever.
TEST(aWadingHorseStepsHigh)
{
    double high[2][3] = {};
    for (int wet = 0; wet < 2; ++wet)
        for (int gait = 0; gait < 3; ++gait)
        {
            sim::Horse h;
            h.deep = wet ? 34 : 0;
            int down = 0, all = 0;
            for (double t = 0; t < 4; t += kFrame)
            {
                h.tick(kFrame, {1, 0, gait});
                for (int i = 0; t > 2 && i < kLegs; ++i)
                {
                    high[wet][gait] = std::max(high[wet][gait], toe(h, i).z);
                    down += h.motion.legs.hooves[i].planted;
                    ++all;
                }
            }
            ht::note("gait %d, %s: hooves rise %.1f cm and stand %.0f%% of the time", gait, wet ? "wading" : "dry", high[wet][gait], 100. * down / all);
            CHECK(down > all * .2);
        }
    for (int gait = 0; gait < 3; ++gait)
        CHECK(high[1][gait] > high[0][gait] + 8);
}

HORSETEST_MAIN()
