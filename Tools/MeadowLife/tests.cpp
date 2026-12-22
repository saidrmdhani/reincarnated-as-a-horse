// The meadow's creatures keep to the ground they stand on, leave in time and come back.
#include "Features/MeadowLife/Meadow.h"
#include "horsetest.h"

using namespace meadow;

namespace
{
// Rolling ground with a pond, trees to run round and bushes to get lost in.
struct Field : Land
{
    double hill = 0, wide = 900;
    std::vector<Vec> trunks, bushes;
    Vec pond{1e9, 0, 0};
    Rail wall;                // with a gap this far along it, between two stones
    std::vector<double> gaps;

    double z(double x, double y) const { return hill * (std::sin(x / wide) + std::cos(y / (wide * .8))); }
    bool stand(Vec from, Vec& at, Vec& normal) override
    {
        if (wall.on)
        {
            const Vec run = unit(wall.b - wall.a);
            const double on = ((from.x - wall.a.x) * run.x + (from.y - wall.a.y) * run.y) / (run.x * run.x + run.y * run.y);
            const Vec top = wall.a + run * on;
            if (on > 0 && on < length(wall.b - wall.a) && flat(from - top) < 2 && from.z > top.z &&
                std::none_of(gaps.begin(), gaps.end(), [&](double gap) { return std::fabs(on - gap) < 1.5; }))
            {
                at = {from.x, from.y, top.z}, normal = kUp;
                return true;
            }
        }
        at = {from.x, from.y, z(from.x, from.y)};
        const double e = 2;
        normal = unit({(z(from.x - e, from.y) - z(from.x + e, from.y)) / (2 * e), (z(from.x, from.y - e) - z(from.x, from.y + e)) / (2 * e), 1});
        return at.z <= from.z && flat(at - pond) > 250;
    }
    bool clear(Vec from, Vec to) override
    {
        const Vec way = to - from;
        const double l = std::max(flat(way), 1.);
        for (Vec t : trunks)
        {
            const double along = std::clamp(((t.x - from.x) * way.x + (t.y - from.y) * way.y) / (l * l), 0., 1.);
            // Already brushing one, it may still go away from it.
            if (along > 0 && flat(from + way * along - t) < 35)
                return false;
        }
        return flat(to - pond) > 250;
    }
    bool open(Vec at) override
    {
        return std::none_of(bushes.begin(), bushes.end(), [&](Vec b) { return flat(at - b) < 60; });
    }
    Vec on(double x, double y) const { return {x, y, z(x, y)}; }
};

Field field(ht::Gen& g)
{
    Field f;
    f.hill = g.range(0, 90);
    f.wide = g.range(600, 1500);
    return f;
}

double fps(ht::Gen& g) { return g.pick(std::vector<double>{30, 60, 90, 144}); }
Vec tip(const Part& p, Vec local) { return p.at + p.turn.turn({local.x * p.scale.x, local.y * p.scale.y, local.z * p.scale.z}); }
const Vec kBeak{6.5, 0, 1.35}, kToes{0, 0, -4.2}, kPaw{1, 0, -13};
} // namespace

PROPERTY(a_feeding_bird_stands_on_its_own_feet, 150)
{
    Field f = field(g);
    Bird b;
    b.start(uint32_t(g.between(1, 1 << 30)), f.on(g.range(-500, 500), g.range(-500, 500)), g.between(0, 2));
    const Vec home = b.at;
    const double dt = 1 / fps(g);
    double lowest = 1e9, moved = 0;
    int pecks = 0;
    bool down = false;
    std::array<Part, 7> last = b.pose();
    for (double t = 0; t < 30; t += dt)
    {
        const Vec was = b.at;
        b.step(dt, f, nullptr, {}, home);
        const auto pose = b.pose();
        const Vec beak = tip(pose[1], kBeak);
        const double over = beak.z - f.z(beak.x, beak.y);
        lowest = std::min(lowest, over);
        if (over < 1.6 && !down)
            ++pecks;
        down = over < 1.6;
        moved += flat(b.at - was);
        for (int i = 0; i < 2; ++i)
        {
            const Vec foot = tip(pose[5 + i], kToes);
            const double gap = foot.z - f.z(foot.x, foot.y);

            CHECK(gap > -1.4 && gap < (b.hop >= 0 ? 9 : 1.4));
            // A foot that isn't hopping stays where it is.
            if (b.hop < 0 && flat(b.at - was) == 0)
                CHECK(flat(foot - tip(last[5 + i], kToes)) < .4);
        }
        last = pose;
        CHECK(b.grounded());
        CHECK(flat(b.at - home) < 260);
    }
    ht::note("beak came within %.2f of the ground, %d pecks, walked %.0f", lowest, pecks, moved);
    CHECK(lowest > -2.2);
    CHECK(pecks >= 4);
    CHECK(moved > 20);
}

PROPERTY(a_birds_head_is_still_between_flicks, 60)
{
    Field f;
    Bird b;
    b.start(uint32_t(g.between(1, 1 << 30)), {}, 0);
    int still = 0, frames = 0;
    double look = b.look;
    for (double t = 0; t < 30; t += 1 / 60.)
    {
        b.step(1 / 60., f, nullptr, {}, {});
        CHECK(std::fabs(wrap(b.look - look)) < 17);
        still += std::fabs(wrap(b.look - look)) < .5;
        ++frames;
        look = b.look;
    }
    ht::note("still for %d of %d frames", still, frames);
    CHECK(still > frames * .6 && still < frames * .995);
}

PROPERTY(a_perched_bird_keeps_to_its_rail, 150)
{
    Field f;
    const Vec run = unit(toward(g.range(-180, 180)) + Vec{0, 0, g.range(-.15, .15)});
    const Vec a{g.range(-50, 50), 900, 92};
    const double long_ = g.range(40, 180), dt = 1 / fps(g);
    const Rail rail{a, a + run * long_, true};
    f.wall = rail;
    for (double gap = g.range(5, 40); gap < long_; gap += g.range(18, 50))
        f.gaps.push_back(gap);
    Bird b;
    b.start(uint32_t(g.between(1, 1 << 30)), {}, g.between(0, 2));
    const Vec own = perch(f, rail, long_ * g.range(.1, .9));
    b.leave(own, false, .1, rail);
    double t = 0, sat = 0, square = 0, shuffled = 0;
    std::array<Part, 7> last = b.pose();
    for (bool flew = false; t < 45; t += dt)
    {
        const Vec was = b.at;
        const double yaw = b.yaw;
        b.step(dt, f, nullptr, {}, {});
        flew |= b.mood == Bird::Fly;
        const auto pose = b.pose();
        if (flew && b.grounded())
        {
            const double on = dot(b.at - a, run);
            CHECK(length(b.at - own) < 12);
            CHECK(on > 0 && on < long_);
            for (double gap : f.gaps)
                CHECK(b.hop >= 0 || std::fabs(on - gap) > 1.5); // it has hopped over
            // Over the rail, and a hop off it at most.
            const Vec foot = a + run * on;
            CHECK(flat(b.at - foot) < .5 && b.at.z - foot.z > -.5 && b.at.z - foot.z < 5);
            if (b.hop < 0 && length(b.at - was) == 0 && b.yaw == yaw && sat > dt)
                for (int i = 5; i < 7; ++i)
                    CHECK(length(tip(pose[i], kToes) - tip(last[i], kToes)) < .4);
            sat += dt;
            square += dt * (std::fabs(std::fabs(wrap(b.yaw - rail.along())) - 90) < 40);
            CHECK(std::fabs(wrap(b.yaw - yaw)) < 2200 * dt + 1); // it comes round, however quickly
            shuffled += length(b.at - was) > 0;
        }
        last = pose;
    }
    ht::note("sat %.1f s, square to the rail for %.1f", sat, square);
    CHECK(sat > 25);
    CHECK(square > sat - 6);
    CHECK(shuffled > 0);
    // Frightened off it, the rail is behind it.
    b.leave({900, -900, 0}, false, 0);
    for (int i = 0; i < 1200 && !(i > 60 && b.grounded()); ++i)
        b.step(dt, f, nullptr, {}, {900, -900, 0});
    CHECK(b.grounded() && !b.rail.on);
    CHECK(length(b.at - Vec{900, -900, 0}) < .1);
}

PROPERTY(a_frightened_bird_flies_to_its_refuge_and_lands_softly, 250)
{
    Field f = field(g);
    Bird b;
    b.start(uint32_t(g.between(1, 1 << 30)), f.on(0, 0), g.between(0, 2));
    const double dt = 1 / fps(g);
    b.step(dt, f, nullptr, {}, b.at);
    const Vec way = toward(g.range(0, 360)), wind = toward(g.range(0, 360)) * g.range(0, 500);
    const double away = g.range(700, 3600);
    const Vec goal = f.on(way.x * away, way.y * away);
    b.leave(goal, false, g.range(0, .4));
    bool flew = false;
    double t = 0, highest = 0;
    Vec vel = b.vel;
    for (; t < 14 && !(flew && b.grounded()); t += dt)
    {
        const Vec was = b.at;
        const bool standing = b.grounded();
        b.step(dt, f, nullptr, wind, goal);
        flew |= b.mood == Bird::Fly;
        const double over = b.at.z - f.z(b.at.x, b.at.y);
        highest = std::max(highest, over);
        CHECK(over > -8);
        CHECK(length(b.at - was) < 1250 * dt + 7);
        if (b.mood == Bird::Fly && !standing)
        {
            CHECK(length(b.vel - vel) < 3600 * dt + 1);
            CHECK(length(b.vel) < 1250);
        }
        vel = b.vel;
    }
    ht::note("down after %.1f s, %.0f high, coming in at %.0f", t, highest, length(vel));
    CHECK(t < 1.2 + away / 420);
    CHECK(length(b.at - goal) < .1);
    CHECK(highest > 60);
    CHECK(length(vel) < 330);
}

PROPERTY(birds_leave_before_a_horse_reaches_them, 200)
{
    // A fair warning whatever the pace, and none for a horse that stands.
    const double speed = g.range(140, 1100), side = g.range(-60, 60);
    Horse h{{-6000, side, 0}, {speed, 0, 0}};
    const double nerve = g.range(.8, 1.25);
    while (flat(h.at) > reach(h, {}, 80, 250, .5) * nerve && h.at.x < 0)
        h.at.x += speed / 60;
    const double left = -h.at.x / speed;
    ht::note("%.2f s before the hooves at %.0f cm/s", left, speed);
    CHECK(left > .45);
    CHECK(flat(h.at) < 1010);
    h.vel = {};
    CHECK(reach(h, {}, 80, 250, .5) * nerve < 101);
}

PROPERTY(everyone_finds_a_creature_in_the_same_place, 200)
{
    const uint32_t hash = uint32_t(g.between(1, 1 << 30));
    const double clock = g.range(0, 90000), span = g.range(30, 120);
    const int64_t when = epoch(clock, hash, span);
    CHECK(epoch(clock + span, hash, span) == when + 1);
    const Vec middle{g.range(-9000, 9000), g.range(-9000, 9000), 0};
    const Vec a = site(hash, when, 0, middle, 700), b = site(hash, when, 0, middle, 700), c = site(hash, when + 1, 0, middle, 700);
    CHECK(length(a - b) == 0);
    CHECK(length(a - c) > 0);
    CHECK(flat(a - middle) <= 700.001);
}

PROPERTY(a_refuge_lies_away_from_the_horse, 200)
{
    const Vec horse = toward(g.range(0, 360)) * 400;
    const Horse h{horse, unit(horse * -1) * g.range(0, 900)};
    double best = -99;
    Vec goal;
    for (int i = 0; i < 7; ++i)
    {
        const Vec to = toward(i * 360. / 7 + g.range(-20, 20)) * g.range(1500, 3000);
        if (refuge({}, to, h) > best)
            best = refuge({}, to, h), goal = to;
    }
    // Never back past the horse.
    CHECK(dot(unit(goal), unit(horse)) < .1);
}

PROPERTY(a_hare_outruns_a_horse_and_keeps_clear_of_trees, 150)
{
    Field f = field(g);
    Hare hare;
    hare.start(uint32_t(g.between(1, 1 << 30)), f.on(0, 0));
    const Vec goal = f.on(g.range(2600, 5200), g.range(-900, 900));
    for (int i = 0; i < 6; ++i)
    {
        const Vec trunk{g.range(500, goal.x - 500), g.range(-900, 900), 0};
        f.trunks.push_back(trunk);
    }
    const double dt = 1 / fps(g);
    hare.bolt(goal);
    double t = 0, fastest = 0, closest = 1e9, yaw = hare.yaw;
    Horse h{{-500, 0, 0}, {kPi, 0, 0}};
    for (; t < 14 && hare.mood == Hare::Bolt; t += dt)
    {
        const Vec was = hare.at;
        hare.step(dt, f, &h, goal);
        fastest = std::max(fastest, hare.speed);
        CHECK(flat(hare.at - was) < 1200 * dt);
        CHECK(std::fabs(wrap(hare.yaw - yaw)) < 440 * dt);
        yaw = hare.yaw;
        CHECK(std::fabs(hare.at.z - f.z(hare.at.x, hare.at.y)) < 31);
        for (Vec trunk : f.trunks)
            closest = std::min(closest, flat(hare.at - trunk));
    }
    ht::note("there after %.1f s, %.0f cm/s at best, %.0f from a trunk", t, fastest, closest);
    CHECK(closest > 8);
    CHECK(fastest > 950);
    CHECK(t < 14);
    CHECK(flat(hare.at - goal) < 40);
}

PROPERTY(a_hare_keeps_its_feet_on_the_ground, 120)
{
    Field f;
    Hare hare;
    hare.start(uint32_t(g.between(1, 1 << 30)), {});
    const double dt = 1 / fps(g);
    const bool run = g.chance(.5);
    if (run)
        hare.bolt({4000, 0, 0});
    double low = 1e9, high = -1e9;
    auto last = hare.pose();
    for (double t = 0; t < (run ? 3.5 : 25); t += dt)
    {
        hare.step(dt, f, nullptr, {});
        const auto pose = hare.pose();
        double lowest = 1e9;
        for (int i = 5; i < 9; ++i)
        {
            const Vec foot = i < 7 ? tip(pose[i], kPaw) : tip(pose[i], {3, 0, -9});
            lowest = std::min(lowest, foot.z);
        }
        low = std::min(low, lowest), high = std::max(high, lowest);
        CHECK(lowest > -2.2);
        CHECK(lowest < (run ? 14 : 5));
        // Nothing on it jumps between frames.
        for (int i = 0; i < 10; ++i)
            CHECK(length(pose[i].at - last[i].at) < 1900 * dt + 1.5);
        last = pose;
    }
    ht::note("feet between %.1f and %.1f", low, high);
    CHECK(!run || high > 4); // it leaves the ground at a run
}

PROPERTY(nobody_settles_in_a_bush, 150)
{
    Field f = field(g);
    const Vec home = f.on(0, 0);
    while (f.bushes.size() < 12)
        if (const Vec b{g.range(-400, 400), g.range(-400, 400), 0}; flat(b - home) > 70)
            f.bushes.push_back(b);
    Bird bird;
    Hare hare;
    const uint32_t hash = uint32_t(g.between(1, 1 << 30));
    bird.start(hash, home, g.between(0, 2));
    hare.start(hash, home);
    const double dt = 1 / fps(g);
    for (double t = 0; t < 90; t += dt)
    {
        bird.step(dt, f, nullptr, {}, home);
        hare.step(dt, f, nullptr, home);
        for (const Vec b : f.bushes)
        {
            CHECK(bird.hop >= 0 || flat(bird.at - b) >= 60);
            CHECK(hare.speed > 0 || flat(hare.at - b) > 57); // it coasts a little past where it chose to stop
        }
    }
    ht::note("the hare got %.0f cm from home", flat(hare.at - home));
}

TEST(a_hare_freezes_first_and_sits_up_after)
{
    Field f;
    Hare hare;
    hare.start(77, {});
    Horse h{{-900, 0, 0}, {150, 0, 0}};
    bool froze = false;
    for (double t = 0; t < 2; t += 1 / 60.)
    {
        hare.step(1 / 60., f, &h, {});
        froze |= hare.mood == Hare::Freeze;
    }
    CHECK(froze);
    CHECK(hare.crouch > .8);
    h.vel = {};
    h.at.x = -3000;
    bool sat = false;
    for (double t = 0; t < 4; t += 1 / 60.)
    {
        hare.step(1 / 60., f, &h, {});
        sat |= hare.mood == Hare::Sit;
    }
    CHECK(sat);
}

PROPERTY(a_butterfly_wanders_but_arrives, 200)
{
    Butterfly b;
    b.start(uint32_t(g.between(1, 1 << 30)), {});
    const Vec goal{g.range(-500, 500), g.range(-500, 500), g.range(-40, 40)}, wind = toward(g.range(0, 360)) * g.range(0, 160);
    const double dt = 1 / fps(g);
    b.fly(goal);
    double t = 0, path = 0;
    for (; t < 30 && !b.resting; t += dt)
    {
        const Vec was = b.at;
        b.step(dt, wind);
        path += length(b.at - was);
        CHECK(length(b.at - was) < 420 * dt + 6);
    }
    ht::note("landed after %.1f s", t);
    CHECK(b.resting);
    CHECK(length(b.at - goal) < .01);
    CHECK(path > length(goal));
}

HORSETEST_MAIN()
