// Rules of a stream that something moves in. Run: Tools/check WaterWake
#include "../fast/horsetest.h"
#include "../../Source/HorseGame/Features/WaterWake/Ripples.h"

#include <initializer_list>

using wake::Drop;
using wake::Ripples;

namespace
{
constexpr float kLeft = -868, kFlow = 130;

float loudest(const Ripples& r)
{
    float most = 0;
    for (float h : r.heights())
        most = std::max(most, std::abs(h));
    return most;
}

double volume(const Ripples& r)
{
    double sum = 0;
    for (float h : r.heights())
        sum += h;
    return sum;
}

bool finite(const Ripples& r)
{
    for (float h : r.heights())
        if (!std::isfinite(h) || std::abs(h) > 60)
            return false;
    return true;
}
} // namespace

PROPERTY(water_settles_after_any_disturbance_at_any_frame_rate, 24)
{
    Ripples r(kLeft, kFlow);
    double t = 0, ride = g.range(-2000, 2000);
    double x = g.range(-650, -150), y = ride;
    while (t < 1.5)
    {
        const float dt = float(g.range(1. / 240, 1. / 12));
        const double nx = std::clamp(x + g.range(-900, 900) * dt, -700., -100.), ny = y + g.range(-900, 900) * dt;
        r.step(dt, ride);
        r.wade(x, y, nx, ny, float(g.range(6, 16)), dt);
        if (g.chance(.3))
            r.strike(nx, ny, float(g.range(5, 25)), float(g.range(0, 6)));
        x = nx, y = ny, t += dt;
        CHECK(finite(r));
    }
    ht::note("loudest %.2f", loudest(r));
    CHECK(!r.still());
    for (double calm = 0; calm < 14; calm += 1. / 30)
        r.step(1.f / 30, ride);
    ht::note("after %.4f", loudest(r));
    CHECK(loudest(r) < .05);
}

PROPERTY(a_ring_spreads_evenly_and_runs_with_the_current, 30)
{
    Ripples r(kLeft, kFlow);
    r.step(.01f, 0);
    const double x = g.range(-480, -320), y = g.range(-200, 100);
    r.strike(x, y, 12, 4);
    const float dt = 1.f / float(g.range(40, 200));
    double t = 0;
    for (; t < .7; t += dt)
        r.step(dt, 0);
    // The middle of the disturbance has gone downstream with the water.
    double sum = 0, cx = 0, cy = 0;
    for (double dx = -200; dx <= 200; dx += 5)
        for (double dy = -260; dy <= 420; dy += 5)
        {
            const double w = std::pow(r.at(x + dx, y + dy), 2);
            sum += w, cx += w * dx, cy += w * dy;
        }
    ht::note("dt %.4f centre %.1f %.1f after %.2f s", dt, cx / sum, cy / sum, t);
    CHECK_NEAR(cx / sum, 0, 4);
    CHECK_NEAR(cy / sum, kFlow * t, 6);
}

PROPERTY(waves_never_add_or_lose_water, 30)
{
    Ripples r(kLeft, 0);
    r.step(.01f, 0);
    const float depth = float(g.range(1, 6)), radius = float(g.range(9, 20));
    r.strike(g.range(-500, -300), g.range(-200, 200), radius, depth);
    ht::note("volume %.3f for radius %.1f depth %.1f", volume(r), radius, depth);
    CHECK(std::abs(volume(r)) < depth * radius * .05);
}

TEST(a_standing_leg_trails_its_wake_downstream)
{
    Ripples r(kLeft, kFlow);
    for (int k = 0; k < 240; ++k)
    {
        r.step(1.f / 120, 0);
        r.wade(-400, 0, -400, 0, 8, 1.f / 120);
    }
    double up = 0, down = 0;
    for (double dx = -150; dx <= 150; dx += 6)
        for (double dy = 30; dy < 260; dy += 6)
        {
            up += std::abs(r.at(-400 + dx, -dy));
            down += std::abs(r.at(-400 + dx, dy));
        }
    ht::note("upstream %.1f downstream %.1f loudest %.2f", up, down, loudest(r));
    CHECK(down > up * 6);
    CHECK(loudest(r) > .5);
    CHECK(loudest(r) < 6);
}

PROPERTY(a_leg_makes_the_same_wake_at_any_frame_rate, 20)
{
    const double speed = g.range(120, 900), angle = g.range(0, 6.28);
    auto run = [&](float fps) {
        Ripples r(kLeft, kFlow);
        r.step(1.f / fps, 0);
        double x = -400, y = -60;
        for (int k = 0; k < int(fps * .3f); ++k)
        {
            const double nx = x + std::cos(angle) * speed / fps, ny = y + std::sin(angle) * speed / fps;
            r.step(1.f / fps, 0);
            r.wade(x, y, nx, ny, 9, 1.f / fps);
            x = nx, y = ny;
        }
        double sum = 0;
        for (float h : r.heights())
            sum += h * h;
        return std::sqrt(sum);
    };
    const double slow = run(40), fast = run(160);
    ht::note("speed %.0f angle %.2f energy %.2f at 40, %.2f at 160", speed, angle, slow, fast);
    CHECK(slow < fast * 1.6);
    CHECK(fast < slow * 1.6);
}

PROPERTY(foam_stays_on_the_water_and_goes_with_it, 30)
{
    Ripples r(kLeft, kFlow);
    r.step(.01f, 0);
    const double x = g.range(-500, -300), y = g.range(-300, 0);
    r.whiten(x, y, 14, 1);
    const double t = g.range(.2, 1.5);
    for (double s = 0; s < t; s += .01)
        r.step(.01f, 0);
    const double at = y + kFlow * std::ceil(t / .01) * .01;
    ht::note("foam %.2f where it went, %.2f where it was", r.foamAt(x, at), r.foamAt(x, y));
    CHECK(r.foamAt(x, at) > .3);
    CHECK(r.foamAt(x, at) > r.foamAt(x, at - 40) * 2);
}

PROPERTY(the_patch_follows_a_horse_along_the_stream_without_moving_a_wave, 30)
{
    Ripples r(kLeft, 0);
    r.step(.01f, 0);
    const double x = -400, y = g.range(-100, 100);
    r.whiten(x, y, 20, 1);
    double centre = 0;
    const double way = g.chance(.5) ? 1 : -1;
    for (int k = 0; k < 40; ++k)
        r.step(.01f, centre += way * g.range(0, 12));
    ht::note("centre %.0f foam %.2f", centre, r.foamAt(x, y));
    CHECK(r.foamAt(x, y) > .7);
    // Water it has just reached is calm, and nothing wraps around from the far end.
    CHECK(std::abs(r.foamAt(x, centre + way * (wake::kLength / 2 - 60))) < .01);
}

TEST(calm_water_costs_nothing)
{
    Ripples r(kLeft, kFlow);
    CHECK(r.still());
    r.step(.01f, 0);
    CHECK(r.still());
    r.strike(-400, 0, 10, 2);
    CHECK(!r.still());
    for (int k = 0; k < 60 * 25; ++k)
        r.step(1.f / 60, 0);
    CHECK(r.still());
}

PROPERTY(a_drop_falls_back_once, 200)
{
    Drop d;
    d.size = float(g.range(.2, 2));
    d.z = -9;
    d.vz = float(g.range(80, 700));
    d.vx = float(g.range(-500, 500));
    int falls = 0;
    float top = d.z;
    for (int k = 0; k < 2000 && !falls; ++k)
    {
        falls += d.fly(float(g.range(1. / 240, 1. / 20)), -9);
        top = std::max(top, d.z);
    }
    CHECK(falls == 1);
    CHECK(top < 260);
    CHECK(d.age < 1.8);
}

TEST(a_faster_hoof_throws_more_water)
{
    CHECK(wake::splash(30, 0) == 0);
    CHECK(wake::splash(90, 150) < .25);
    CHECK(wake::splash(330, 772) > .8);
    CHECK(wake::splash(700, 800) > wake::splash(330, 772));
}

HORSETEST_MAIN()

PROPERTY(a_gush_grows_with_the_blow_and_needs_water, 200)
{
    const float landed = float(g.range(0, 1.4)), deep = float(g.range(0, 45));
    CHECK(wake::gush(landed, deep) >= 0 && wake::gush(landed, deep) <= 1.6f);
    CHECK(wake::gush(landed + .1f, deep) >= wake::gush(landed, deep));
    CHECK(wake::gush(landed, 0) == 0);
}
