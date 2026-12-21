// How the horse gathers and loses speed, checked natively.
//   Tools/check Foundation
#include "horsetest.h"

#include "Foundation/HorseRules.h"
#include "Foundation/HorseWeight.h"

namespace
{
// The engine's ground step with the horse's own push and brake, at the fixed physics substep.
constexpr float kDt = 1.f / 240;
constexpr float kEngineLimit = 2048; // UCharacterMovementComponent::MaxAcceleration

struct Run
{
    float time = 0, distance = 0;
};

Run stopFrom(float speed, float rise = 0, bool opposed = false)
{
    Run r;
    while (speed > 0 && r.time < 10)
    {
        speed = horse::slowed(speed, kDt, rise, opposed);
        r.distance += speed * kDt;
        r.time += kDt;
    }
    return r;
}

Run reach(float target, float rise = 0)
{
    Run r;
    for (float speed = 0; speed < target && r.time < 10; r.time += kDt)
    {
        speed += kEngineLimit * horse::push(speed, rise) * kDt;
        r.distance += speed * kDt;
    }
    return r;
}
} // namespace

// The old horse stopped from a gallop in a metre and an eighth of a second, with no time to be heavy.
TEST(aGallopTakesTwoMetresToStop)
{
    const Run r = stopFrom(horse::speed(horse::Gait::Gallop));
    ht::note("%.2f s over %.0f cm", r.time, r.distance);
    CHECK(r.time > .5 && r.time < .85);
    CHECK(r.distance > 160 && r.distance < 280);
}

// Controls stay quick: the horse answers within a few frames and never takes a second to do as asked.
TEST(theHorseAnswersAtOnce)
{
    CHECK(reach(horse::speed(horse::Gait::Walk)).time < .14);
    CHECK(reach(horse::speed(horse::Gait::Canter)).time < .5);
    const Run gallop = reach(horse::speed(horse::Gait::Gallop));
    CHECK(gallop.time > .55 && gallop.time < 1);
    CHECK(stopFrom(horse::speed(horse::Gait::Walk)).time < .3);
    // A tenth of a second after letting go at a gallop, the horse has clearly slowed.
    float speed = horse::speed(horse::Gait::Gallop);
    for (int i = 0; i < 24; ++i)
        speed = horse::slowed(speed, kDt);
    CHECK(speed < .75f * horse::speed(horse::Gait::Gallop));
}

PROPERTY(fasterHorsesNeedMoreRoom, 300)
{
    const float a = g.range(20, 760), b = a + g.range(5, 100), rise = g.range(-.5, .5);
    ht::note("%.1f and %.1f on %.2f", a, b, rise);
    CHECK(stopFrom(b, rise).distance > stopFrom(a, rise).distance);
    CHECK(horse::push(b) <= horse::push(a));
    CHECK(horse::brake(b) > horse::brake(a));
}

// Prediction replays combined moves, so splitting a step must not change where the horse ends up.
PROPERTY(brakingDoesNotDependOnTheStep, 300)
{
    const float speed = g.range(50, 772), dt = g.range(.002, .05), share = g.range(.1, .9), rise = g.range(-.4, .4);
    const float once = horse::slowed(speed, dt, rise);
    const float twice = horse::slowed(horse::slowed(speed, dt * share, rise), dt * (1 - share), rise);
    ht::note("%.3f for %.4f s on %.2f: %.4f against %.4f", speed, dt, rise, once, twice);
    CHECK(std::abs(once - twice) < 1.05f); // the last centimetre per second snaps to rest
    CHECK(once >= 0 && once <= speed);
}

PROPERTY(pushingDoesNotDependOnTheStep, 200)
{
    const float rise = g.range(-.3, .3);
    float fine = 0, coarse = 0;
    for (int i = 0; i < 240; ++i)
        fine += kEngineLimit * horse::push(fine, rise, kEngineLimit, 1.f / 480) / 480;
    for (int i = 0; i < 120; ++i)
        coarse += kEngineLimit * horse::push(coarse, rise, kEngineLimit, 1.f / 240) / 240;
    ht::note("%.3f against %.3f on %.2f", fine, coarse, rise);
    CHECK(std::abs(fine - coarse) < .05f);
}

PROPERTY(hillsWeigh, 300)
{
    const float speed = g.range(0, 772), rise = g.range(.05, .65);
    CHECK(horse::push(speed, rise) < horse::push(speed, 0));
    CHECK(horse::push(speed, rise) > .1f); // it still climbs any walkable slope
    CHECK(horse::brake(speed, -rise) < horse::brake(speed, 0));
    CHECK(horse::brake(speed, rise) > horse::brake(speed, 0));
    CHECK(horse::climbSpeed(rise) < 1 && horse::climbSpeed(rise) > .55f);
    CHECK(horse::climbSpeed(-rise) == 1);
}

// Pulling back against a gallop brakes. At a walk it just turns the horse round.
TEST(reiningBack)
{
    CHECK(horse::opposes(-1, 772) && horse::opposes(-.7f, 300));
    CHECK(!horse::opposes(-1, 60) && !horse::opposes(.2f, 772) && !horse::opposes(-.3f, 772));
    CHECK(stopFrom(772, 0, true).distance < stopFrom(772).distance);
}

HORSETEST_MAIN()
