// The path a horse leaves in the grass: HoofWake.h.
#include "horsetest.h"
#include "Features/MeadowCover/HoofWake.h"

using namespace meadow;

static double flat(Vec a, Vec b) { return std::hypot(a.x - b.x, a.y - b.y); }

PROPERTY(the_wake_ends_where_the_feet_were_a_second_ago, 200)
{
    const double speed = g.range(150, 1200), turn = g.range(-1.5, 1.5), fps = g.range(25, 144);
    HoofWake wake;
    const auto feet = [&](double t) {
        return std::fabs(turn) < 1e-3 ? Vec{speed * t, 0, 0} : Vec{speed / turn * std::sin(turn * t), speed / turn * (1 - std::cos(turn * t)), 0};
    };
    double t = 0;
    for (; t < 3; t += 1 / fps)
        wake.step(feet(t), 1 / fps);
    t -= 1 / fps;
    CHECK(flat(wake.at(0), feet(t)) < 1e-6);
    CHECK(flat(wake.tail(), feet(t - kRecover)) < speed / fps + 5);
    // The bowed line the material draws stays on the path the horse took.
    const Vec a = wake.at(0), b = wake.tail();
    const double x = b.x - a.x, y = b.y - a.y, length = std::hypot(x, y);
    if (length > 100)
        for (double k = .1; k < 1; k += .2)
        {
            const double out = wake.bow() * 4 * k * (1 - k);
            const Vec c{a.x + x * k - y / length * out, a.y + y * k + x / length * out, 0};
            double nearest = 1e9;
            for (double s = 0; s <= kRecover; s += .02)
                nearest = std::min(nearest, flat(c, feet(t - s)));
            ht::note("speed %.0f turn %.2f bow %.0f off %.1f", speed, turn, wake.bow(), nearest);
            CHECK(nearest < 45);
        }
}

TEST(the_grass_stands_up_again_a_second_after_a_stop)
{
    HoofWake wake;
    double x = 0;
    for (int i = 0; i < 90; ++i)
        wake.step({x += 900 / 60., 0, 0}, 1 / 60.);
    CHECK(flat(wake.tail(), {x, 0, 0}) > 700);
    for (int i = 0; i < 66; ++i)
        wake.step({x, 0, 0}, 1 / 60.);
    CHECK(flat(wake.tail(), {x, 0, 0}) < 1);
    CHECK(wake.bow() == 0);
}

TEST(a_teleport_starts_a_fresh_wake)
{
    HoofWake wake;
    for (int i = 0; i < 90; ++i)
        wake.step({i * 10., 0, 0}, 1 / 60.);
    wake.step({9000, 9000, 0}, 1 / 60.);
    CHECK(flat(wake.tail(), {9000, 9000, 0}) < 1e-9);
}

// Found on film: petals smeared into orange streaks across the path of the hooves.
PROPERTY(a_flower_on_the_path_keeps_its_shape, 500)
{
    const double at = g.range(-120, 120), wide = g.range(3, 25);
    const double now = wide + part(at + wide) - part(at);
    ht::note("a head %.0f cm wide at %.0f is drawn %.0f wide", wide, at, now);
    CHECK(now >= wide && now < wide * 1.7);
}

HORSETEST_MAIN()
