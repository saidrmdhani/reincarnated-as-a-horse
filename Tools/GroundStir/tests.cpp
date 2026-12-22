// Loose things fall, roll and settle like things, and dust hangs in the air.
#include "Features/GroundStir/Stir.h"
#include "horsetest.h"

using namespace stir;

namespace
{
Kind anyKind(ht::Gen& g) { return Kind(g.between(0, int(Kind::Count) - 1)); }

Ground slope(ht::Gen& g, double most)
{
    const double tilt = g.range(0, most), way = g.range(0, 360);
    return {{0, 0, 0}, lowpoly::about({std::cos(way), std::sin(way), 0}, tilt).turn({0, 0, 1})};
}

double height(const Piece& p, const Ground& g) { return dot(p.at - g.at, g.normal); }

Piece thrown(ht::Gen& g)
{
    Piece p;
    p.kind = anyKind(g);
    p.size = g.range(.7, 1.3);
    p.at = {g.range(-20, 20), g.range(-20, 20), g.range(20, 120)};
    p.vel = {g.range(-400, 400), g.range(-400, 400), g.range(-100, 400)};
    p.spin = {g.range(-20, 20), g.range(-20, 20), g.range(-20, 20)};
    p.turn = lowpoly::about(lowpoly::unit({g.range(-1, 1), g.range(-1, 1), g.range(-1, 1)}), g.range(0, 360));
    p.wake();
    return p;
}
} // namespace

PROPERTY(everything_thrown_comes_to_rest_on_the_ground, 300)
{
    Piece p = thrown(g);
    const Ground ground = slope(g, 12);
    const double fps = g.pick(std::vector<double>{30, 60, 90, 144});
    double t = 0;
    for (; t < 12 && !p.asleep; t += 1 / fps)
    {
        step(p, ground, {}, 1 / fps);
        CHECK(height(p, ground) > -.1);
    }
    ht::note("kind %d after %.1f s", int(p.kind), t);
    CHECK(p.asleep);
    CHECK(std::abs(height(p, ground) - support(p, ground.normal)) < .1);
    if (form(p.kind).half > 0)
        CHECK(std::abs(dot(p.turn.turn({1, 0, 0}), ground.normal)) < .1);
}

PROPERTY(the_ground_only_takes_energy, 200)
{
    Piece p = thrown(g);
    if (p.kind == Kind::Leaf)
        p.kind = Kind::Cone;
    auto energy = [](const Piece& q) {
        const double r = form(q.kind).radius * q.size, h = (form(q.kind).half + form(q.kind).radius) * q.size;
        const Vec axis = q.turn.turn({1, 0, 0});
        const double roll = dot(q.spin, axis), whirl = dot(q.spin, q.spin) - roll * roll;
        return .5 * dot(q.vel, q.vel) + kGravity * q.at.z + .2 * r * r * roll * roll + h * h / 6 * std::max(0., whirl);
    };
    double least = energy(p);
    for (int i = 0; i < 400 && !p.asleep; ++i)
    {
        step(p, {}, {}, 1. / 120);
        const double now = energy(p);
        const double lump = kGravity * 2 * form(p.kind).half * p.size; // tumbling end over end lifts its middle
        if (now > least * 1.02 + 2000 + lump)
            ht::note("kind %d step %d: %.0f after %.0f", int(p.kind), i, now, least);
        CHECK(now <= least * 1.02 + 2000 + lump);
        least = std::min(least, now);
    }
}

PROPERTY(a_hoof_sends_things_ahead_of_it_and_never_into_the_ground, 300)
{
    Piece p;
    p.kind = anyKind(g);
    const double way = g.range(0, 6.283), speed = g.range(150, 1400), dt = 1 / g.range(30, 144);
    const Vec dir{std::cos(way), std::sin(way), 0};
    p.at = {0, 0, support(p, {0, 0, 1})};
    const Vec from = dir * -g.range(1, speed * dt) + Vec{0, 0, 3};
    CHECK(kick(p, from, from + dir * (speed * dt), dt));
    CHECK(!p.asleep);
    CHECK(p.vel.z >= 0);
    CHECK(length(p.vel) < speed * 2);
}

TEST(a_kicked_cone_travels_and_stops)
{
    Piece p;
    p.kind = Kind::Cone;
    p.at = {0, 0, support(p, {0, 0, 1})};
    CHECK(kick(p, {-12, 1, 3}, {2, 1, 3}, 1. / 60));
    int hops = 0;
    bool touched = true;
    double t = 0;
    for (; t < 6 && !p.asleep; t += 1. / 60)
    {
        step(p, {}, {}, 1. / 60);
        hops += p.touching && !touched;
        touched = p.touching;
    }
    ht::note("went %.0f cm, %.0f across, in %.1f s, %d landings", p.at.x, p.at.y, t, hops);
    CHECK(p.asleep && hops >= 1);
    CHECK(p.at.x > 60 && p.at.x < 900);
}

TEST(a_heavy_landing_makes_stones_hop_and_a_walk_does_not)
{
    Piece near, far, calm;
    near.at = {30, 0, 4}, far.at = {300, 0, 4}, calm.at = {30, 0, 4};
    shake(near, {}, 1), shake(far, {}, 1), shake(calm, {}, .2);
    CHECK(!near.asleep && near.vel.z > 20);
    CHECK(far.asleep && calm.asleep);
}

TEST(leaves_lift_in_a_passing_horses_air_and_settle_again)
{
    Piece leaf;
    leaf.kind = Kind::Leaf;
    leaf.at = {0, 60, 1};
    const Vec gallop{1000, 0, 0};
    double top = 0, t = -1;
    for (; t < 10; t += 1. / 60)
    {
        const Vec horse{t * 1000, 0, 80};
        const Vec air = slipstream(leaf.at, horse, gallop);
        if (leaf.asleep && length(air) > kLeafLift)
            leaf.wake();
        step(leaf, {}, air, 1. / 60);
        top = std::max(top, leaf.at.z);
        if (t > 1 && leaf.asleep)
            break;
    }
    ht::note("rose %.0f cm, carried %.0f cm, settled after %.1f s", top, leaf.at.x, t);
    CHECK(top > 15 && top < 250);
    CHECK(leaf.at.x > 20);
    CHECK(leaf.asleep);
}

PROPERTY(the_slipstream_is_never_faster_than_the_horse_and_stands_still_with_it, 200)
{
    const Vec v{g.range(-1200, 1200), g.range(-1200, 1200), 0};
    const Vec at{g.range(-800, 800), g.range(-800, 800), g.range(-100, 100)};
    CHECK(length(slipstream(at, {}, v)) <= length(v));
    CHECK(length(slipstream(at, {}, {})) == 0);
}

PROPERTY(dust_hangs_drifts_and_thins_the_same_at_every_frame_rate, 200)
{
    Billow a;
    a.at = {0, 0, 5}, a.vel = {g.range(-200, 200), g.range(-200, 200), g.range(0, 150)};
    a.life = g.range(2, 4), a.size = 1;
    Billow b = a;
    const Vec wind{g.range(-300, 300), g.range(-300, 300), 0};
    double last = 2;
    for (int i = 0; i < 60; ++i)
        a.step(wind, 0, 1. / 30);
    for (int i = 0; i < 288; ++i)
    {
        b.step(wind, 0, 1. / 144);
        CHECK(b.shade() >= 0 && b.shade() <= 1);
        if (b.age > .1)
            CHECK(b.shade() <= last + 1e-9);
        last = b.shade();
    }
    CHECK(length(a.at - b.at) < 3);
    CHECK(b.at.z >= 0);
    CHECK(std::abs(a.swell() - b.swell()) < .01);
}

TEST(only_a_sliding_hoof_ploughs)
{
    Skid s;
    int throws = 0;
    for (int i = 0; i < 30; ++i) // half a second at 200 cm/s
        throws += s.drag({i * 200. / 60, 0, 0}, 200, true, 1. / 60);
    CHECK(throws >= 5 && throws <= 7);
    CHECK(s.run > 90 && s.run < 100);
    s.drag({100, 0, 0}, 200, false, 1. / 60);
    CHECK(s.run == 0);
    CHECK(s.drag({100, 0, 0}, 20, true, 1. / 60) == 0);
    CHECK(s.run == 0);
}

PROPERTY(litter_stays_in_its_cell_and_is_the_same_every_visit, 300)
{
    const int cx = g.between(-200, 200), cy = g.between(-200, 200), i = g.between(0, kSeeds - 1);
    const Seed a = seed(cx, cy, i), b = seed(cx, cy, i);
    CHECK(a.x == b.x && a.y == b.y && a.pick == b.pick);
    CHECK(a.x >= cx * kCell && a.x < (cx + 1) * kCell);
    CHECK(a.y >= cy * kCell && a.y < (cy + 1) * kCell);
}

TEST(trees_drop_cones_and_open_grass_stays_clear)
{
    int open = 0, trail = 0, crown = 0, cones = 0;
    for (int i = 0; i < 4000; ++i)
    {
        const double pick = seed(i % 63, i / 63, i % kSeeds).pick;
        Kind k;
        open += litter(pick, false, false, k);
        trail += litter(pick, true, false, k);
        if (litter(pick, false, true, k))
            ++crown, cones += k == Kind::Cone;
    }
    CHECK(open < 600 && trail > 1800 && crown > 3000 && cones > 1000);
}

HORSETEST_MAIN()
