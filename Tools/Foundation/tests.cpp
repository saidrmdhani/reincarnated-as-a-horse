// The horse's rules and the probe decisions, checked natively in well under a second.
//   Tools/check Foundation
#include "horsetest.h"

#include "Features/RailFixture/RailRules.h"
#include "Features/RideNaqeeb/RidingStressRules.h"
#include "Features/RideNaqeeb/JumpProbeTiming.h"
#include "Foundation/CommandLine.h"
#include "Foundation/HorseRules.h"
#include "Foundation/ProbeRules.h"

#include <array>
#include <string>

using horse::Gait;

constexpr Gait kGaits[] = {Gait::Walk, Gait::Trot, Gait::Canter, Gait::Gallop};

// ---------------------------------------------------------------------------------------------
// Gaits and inputs

TEST(gaitsGetFaster)
{
    for (int i = 1; i < horse::kGaitCount; ++i)
        CHECK(horse::kGaitSpeed[i] > horse::kGaitSpeed[i - 1]);
    CHECK(horse::speed(Gait(9)) == horse::speed(Gait::Gallop)); // Out-of-range requests clamp, never read past the table.
}

// Gait and steering travel inside every saved move. Both must survive the trip for each input.
TEST(inputsRoundTripThroughCompressedFlags)
{
    for (Gait gait : kGaits)
        for (int steer : {-1, 0, 1})
        {
            const uint8_t flags = horse::encodeInputs(gait, steer);
            CHECK(horse::decodeGait(flags) == gait);
            CHECK(horse::decodeSteering(flags) == steer);
            CHECK((flags & 0x0f) == 0); // Engine-owned flags (jump, crouch, reserved) stay untouched.
        }
}

// ---------------------------------------------------------------------------------------------
// The body. #76 and #79: probes used the 34 cm capsule where the horse is 156 cm long.

// Independent oracle: project every corner of every swept box onto the axis.
static double cornerReach(double yawDeg, double axisDeg)
{
    const double y = yawDeg * 3.14159265358979323846 / 180, a = axisDeg * 3.14159265358979323846 / 180;
    const double fx = std::cos(y), fy = std::sin(y), ax = std::cos(a), ay = std::sin(a);
    double best = 0;
    for (const horse::BodyPart& p : horse::kBody)
        for (int sx : {-1, 1})
            for (int sy : {-1, 1})
            {
                const double cx = sx * p.ex * fx - sy * p.ey * fy, cy = sx * p.ex * fy + sy * p.ey * fx;
                best = std::max(best, cx * ax + cy * ay);
            }
    return best;
}

PROPERTY(reachIsTheBodysFurthestCorner, 2000)
{
    const double yaw = g.range(-360, 360), axis = g.range(-360, 360);
    ht::note("yaw %.3f axis %.3f", yaw, axis);
    CHECK_NEAR(horse::reach(yaw, axis), cornerReach(yaw, axis), 1e-9);
    const double d = (axis - yaw) * 3.14159265358979323846 / 180;
    CHECK_NEAR(horse::reachAlong(std::cos(d), std::sin(d)), horse::reach(yaw, axis), 1e-9);
}

PROPERTY(bodyReachesFurtherThanTheCapsule, 2000)
{
    const double yaw = g.range(0, 360), axis = g.range(0, 360);
    ht::note("yaw %.3f axis %.3f", yaw, axis);
    CHECK(horse::reach(yaw, axis) >= horse::kCapsuleRadius);
    CHECK(horse::reach(yaw, axis) <= std::hypot(horse::headOnReach(), horse::halfWidth()) + 1e-9); // The corner.
    CHECK(horse::reach(yaw, axis) >= horse::halfWidth() - 1e-9);
}

TEST(headOnAndSideOnReach)
{
    CHECK_NEAR(horse::reach(0, 0), horse::headOnReach(), 1e-9);
    CHECK_NEAR(horse::reach(90, 0), horse::halfWidth(), 1e-9);
    CHECK(horse::headOnReach() - horse::kCapsuleRadius > 120); // The #76 gap: a fence stop 122 cm off.
}

// RidingMovement sweeps a widened box at the middle yaw of a turn. It must enclose the body at
// every yaw on the way, or a turning horse clips a post that both end poses clear.
PROPERTY(turnSweepEnclosesEveryIntermediateYaw, 3000)
{
    const horse::BodyPart& p = horse::kBody[size_t(g.between(0, 1))];
    const double halfAngle = g.range(0, 1.5707963), along = g.range(-halfAngle, halfAngle);
    const horse::Extents2 e = horse::sweptExtents(p.ex, p.ey, halfAngle);
    ht::note("half angle %.4f rad, offset %.4f rad", halfAngle, along);
    for (int sx : {-1, 1})
        for (int sy : {-1, 1})
        {
            const double x = sx * p.ex * std::cos(along) - sy * p.ey * std::sin(along);
            const double y = sx * p.ex * std::sin(along) + sy * p.ey * std::cos(along);
            CHECK(std::fabs(x) <= e.x + 1e-9);
            CHECK(std::fabs(y) <= e.y + 1e-9);
        }
}

// Independent oracle for sphereContact: bisect on an overlap test between the sphere and each shape.
static bool overlaps(double d, double r, double cz)
{
    for (const horse::BodyPart& p : horse::kBody)
    {
        // Closest point of the box (centred at the origin, front face at +ex) to the sphere centre (d, 0, cz).
        const double x = std::clamp(d, -p.ex, p.ex), z = std::clamp(cz, horse::partBottom(p), horse::partTop(p));
        if ((d - x) * (d - x) + (cz - z) * (cz - z) < r * r)
            return true;
    }
    const double z = std::clamp(cz, double(horse::kCapsuleRadius), 2. * horse::kCapsuleHalfHeight - horse::kCapsuleRadius);
    return d * d + (cz - z) * (cz - z) < (r + horse::kCapsuleRadius) * (r + horse::kCapsuleRadius);
}

PROPERTY(sphereContactIsWhereTheBodyFirstTouches, 1500)
{
    const double r = g.range(5, 150), cz = g.range(-100, 250);
    const double d = horse::sphereContact(r, cz);
    ht::note("radius %.2f centre %.2f above ground -> contact %.3f", r, cz, d);
    if (d > 0)
    {
        CHECK(overlaps(d - 0.01, r, cz));
        CHECK(!overlaps(d + 0.01, r, cz));
    }
    else
        CHECK(!overlaps(0.01, r, cz));
}

// The rail window is computed for the capsule. Every takeoff inside it must also lift the leg and
// torso boxes over the rail while they overlap it, or a horse that "cleared" in the test clips the rail.
PROPERTY(bodyClearsRailInsideCapsuleWindow, 400)
{
    const Gait gait = g.chance(.5) ? Gait::Gallop : Gait::Canter;
    const float speed = horse::speed(gait), jump = horse::kJumpZVelocity, gravity = horse::kDefaultGravityZ;
    const auto w = rail::takeoffWindow(speed, jump, gravity, horse::kCapsuleRadius, 5);
    if (!w)
        return;
    const double x0 = g.range(w->earliest, w->latest);
    ht::note("gait %d takeoff %.2f in [%.2f, %.2f]", int(gait), x0, double(w->earliest), double(w->latest));
    for (const horse::BodyPart& p : horse::kBody)
    {
        const double need = std::max(0.0, rail::kHeight - horse::partBottom(p)), reach = rail::kThickness / 2 + p.ex;
        for (double t = 0; t < 2 * jump / -gravity; t += 5e-4)
            if (std::fabs(x0 + speed * t) < reach)
                CHECK(jump * t + gravity * t * t / 2 >= need);
    }
}

// ---------------------------------------------------------------------------------------------
// Movement timing

PROPERTY(substepsCoverTheFrameAtTwoHundredFortyHertz, 3000)
{
    const float delta = float(g.chance(.1) ? g.range(0, 1e-3) : g.range(0, 0.6));
    const int n = horse::substeps(delta);
    ht::note("delta %.6f -> %d substeps", double(delta), n);
    CHECK(n >= 1 && n <= horse::kMaxSubsteps);
    if (n < horse::kMaxSubsteps)
        CHECK(delta / float(n) <= 1.f / horse::kSubstepHz + 1e-6f);
}

PROPERTY(hitchSplitsNeverExceedTheMoveLimit, 3000)
{
    const float limit = float(g.range(0.01, 0.1)), delta = float(g.range(0, 1.2));
    const int n = horse::hitchSplits(delta, limit);
    ht::note("delta %.4f limit %.4f -> %d", double(delta), double(limit), n);
    CHECK(n >= 1 && n <= horse::kMaxHitchSplits);
    if (n < horse::kMaxHitchSplits)
        CHECK(delta / float(n) <= limit * (1 + 1e-5f));
}

// The cases HorseGame.Foundation.JumpBufferHitch covered in Unreal, now natively.
TEST(jumpBufferHitchCases)
{
    horse::JumpBuffer b;
    b.Consume(true, false, .01f);
    CHECK(!b.Consume(false, true, .5f)); // Stale on the first grounded poll.
    b.Consume(true, false, .25f);
    CHECK(!b.Consume(false, true, .01f)); // A stall between an airborne press and touchdown.
    b.Consume(true, false, .01f);
    b.Consume(false, false, .14f);
    CHECK(!b.Consume(false, true, .03f)); // Expired before the grounded poll.
    b.Consume(true, false, .03f);
    CHECK(b.Consume(false, true, .03f) && !b.Consume(false, true, .03f)); // A recent press fires once.
}

// An inactive rider (menu open, controls taken) drops any queued press.
TEST(jumpBufferInactiveDropsQueuedPress)
{
    horse::JumpBuffer b;
    b.Consume(true, false, .01f);
    CHECK(!b.Consume(false, true, .01f, false));
    CHECK(!b.Consume(false, true, .01f));
}

// Left and right together mean "face the controller" and steer neither way.
TEST(faceControllerUsesBothSteeringBits)
{
    for (int g = 0; g < horse::kGaitCount; ++g)
    {
        const uint8_t flags = horse::encodeInputs(Gait(g), 1, true);
        CHECK(horse::decodeFaceController(flags) && horse::decodeSteering(flags) == 0 && horse::decodeGait(flags) == Gait(g));
        CHECK(!horse::decodeFaceController(horse::encodeInputs(Gait(g), -1)));
    }
}

// For any frame pacing: no jump without a press, at most one jump per press, and a press made
// while grounded jumps on that same poll.
PROPERTY(jumpBufferFiresAtMostOncePerPress, 1500)
{
    horse::JumpBuffer b;
    int presses = 0, jumps = 0;
    for (int frame = 0; frame < 200; ++frame)
    {
        const bool press = g.chance(.05), grounded = g.chance(.6);
        const float dt = float(g.range(1. / 240, 1. / 15));
        const bool jumped = b.Consume(press, grounded, dt);
        presses += press, jumps += jumped;
        if (press && grounded)
            CHECK(jumped);
        CHECK(jumps <= presses);
        if (!press && jumped)
            CHECK(presses > 0);
    }
}

// ---------------------------------------------------------------------------------------------
// The rail

TEST(gallopClearsTheRailAndWalkCannot)
{
    const auto gallop = rail::takeoffWindow(horse::speed(Gait::Gallop), horse::kJumpZVelocity, horse::kDefaultGravityZ,
                                            float(horse::kCapsuleRadius), 5);
    CHECK(gallop.has_value());
    if (gallop)
        CHECK(gallop->latest - gallop->earliest >= 100);
    CHECK(!rail::takeoffWindow(horse::speed(Gait::Walk), horse::kJumpZVelocity, horse::kDefaultGravityZ,
                               float(horse::kCapsuleRadius), 5));
    CHECK(rail::kHeight > horse::kMaxStepHeight);
}

// Any takeoff inside the window clears the rail: the capsule's bottom is above the rail top plus
// the margin for the whole time it overlaps the rail's thickness. Checked by stepping the arc.
PROPERTY(everyTakeoffInTheWindowClearsTheRail, 1500)
{
    const float speed = float(g.range(300, 1200)), jump = float(g.range(250, 700)), gravity = float(g.range(-1500, -600));
    const auto w = rail::takeoffWindow(speed, jump, gravity, horse::kCapsuleRadius, 5);
    if (!w)
        return;
    const double x0 = g.range(w->earliest, w->latest), reach = rail::kThickness / 2 + horse::kCapsuleRadius;
    ht::note("speed %.1f jump %.1f gravity %.1f takeoff %.2f in [%.2f, %.2f]", double(speed), double(jump), double(gravity), x0,
             double(w->earliest), double(w->latest));
    for (double t = 0; t < 2 * jump / -gravity; t += 1e-3)
    {
        const double x = x0 + speed * t, h = jump * t + gravity * t * t / 2;
        if (std::fabs(x) < reach - 0.5)
            CHECK(h >= rail::kHeight + 5 - 0.5);
    }
}

// ---------------------------------------------------------------------------------------------
// Probe decisions

// #79: a leg that cannot finish at its own target leaves the rider circling until the probe
// times out. Arrival is measured from the point the rider steers at.
PROPERTY(aLegFinishesAtItsTarget, 1000)
{
    probe::Leg leg{{g.range(-5000, 5000), g.range(-5000, 5000)}, g.range(20, 400)};
    CHECK(leg.reached(leg.target));
    const double angle = g.range(0, 6.2831853), r = g.range(0, leg.arrive * 0.999);
    CHECK(leg.reached({leg.target.x + r * std::cos(angle), leg.target.y + r * std::sin(angle)}));
}

// #83: progress counted per frame flagged a slow, steady rider as stuck at high frame rates.
// Any rider that closes `step` every `patience` seconds must never be flagged, at any pacing.
PROPERTY(steadyRiderIsNeverStuck, 1500)
{
    probe::Progress p;
    const double speed = g.range(p.step / p.patience * 1.05, 900);
    double remaining = g.range(2000, 20000);
    bool moving = true;
    double t = 0;
    while (remaining > 0 && t < 120)
    {
        const double dt = g.chance(.02) ? g.range(.1, .5) : g.range(1. / 240, 1. / 20);
        remaining -= speed * dt;
        t += dt;
        moving = moving && p.update(remaining, dt);
    }
    ht::note("speed %.2f cm/s", speed);
    CHECK(moving);
}

PROPERTY(stalledRiderIsFlagged, 500)
{
    probe::Progress p;
    double remaining = g.range(500, 5000), t = 0;
    bool moving = true;
    while (t < p.patience + 1)
    {
        const double dt = g.range(1. / 240, 1. / 20);
        remaining -= g.range(-1, 1) * dt; // Jitters on the spot.
        t += dt;
        moving = p.update(remaining, dt);
    }
    CHECK(!moving);
}

// #80, #81: a probe that aims straight at a distant turnaround cuts across bends and rides into
// whatever stands beside the trail. Following the curve keeps every aim point on the lane.
PROPERTY(curveFollowingAimsAlongTheLane, 1000)
{
    const double amp = g.range(0, 600), wave = g.range(800, 4000), lane = g.range(-150, 150), ahead = g.range(100, 400);
    auto curve = [&](double x) { return amp * std::sin(x / wave * 6.2831853); };
    const double at = g.range(-8000, 8000), goal = g.range(-8000, 8000);
    const probe::Point aim = probe::alongCurve(curve, at, goal, ahead, lane);
    ht::note("amp %.1f wave %.1f at %.1f goal %.1f", amp, wave, at, goal);
    CHECK_NEAR(aim.y, curve(aim.x) + lane, 1e-9);
    CHECK(std::fabs(aim.x - at) <= ahead + 1e-9);
    CHECK((goal - at) * (aim.x - at) >= 0); // Never aims away from the goal.
}

// ---------------------------------------------------------------------------------------------
// Command lines. #82: FParse::Value stopped at the first comma and dropped two of three numbers.

PROPERTY(commaSeparatedValuesArriveWhole, 1000)
{
    char buf[128];
    const int face = g.between(0, 5);
    const double u = g.range(-1, 1), v = g.range(-1, 1);
    std::snprintf(buf, sizeof buf, "%d,%.17g,%.17g", face, u, v);
    const std::string before = g.chance(.5) ? "/Game/Map -server -PlanetSeed=4 " : "";
    const std::string after = g.chance(.5) ? " -PastureFeatures=PlanetGround,PlanetGroundProbe -nullrhi" : "";
    const std::string line = before + (g.chance(.5) ? "-" : "") + "PlanetAnchor=" + buf + after;
    ht::note("%s", line.c_str());
    const auto value = cmdline::value(line, "PlanetAnchor=");
    CHECK(value && *value == buf);
    const auto parts = value ? cmdline::numbers(*value) : std::nullopt;
    CHECK(parts && parts->size() == 3);
    if (parts && parts->size() == 3)
    {
        CHECK((*parts)[0] == face);
        CHECK((*parts)[1] == u);
        CHECK((*parts)[2] == v);
    }
}

TEST(commandLineEdges)
{
    CHECK(!cmdline::value("-server -nullrhi", "PlanetAnchor="));
    CHECK(*cmdline::value("-planetanchor=1,2,3", "PlanetAnchor=") == "1,2,3");
    CHECK(*cmdline::value("-X=\"a b,c\" -Y=2", "X=") == "a b,c");
    CHECK(!cmdline::value("-NotPlanetAnchor=1", "PlanetAnchor="));
    CHECK(*cmdline::value("-A=1 -A=2", "A=") == "2");
    CHECK(!cmdline::numbers("1,,2"));
    CHECK(!cmdline::numbers("1,2x"));
    CHECK(!cmdline::numbers(""));
}

HORSETEST_MAIN()

PROPERTY(onlyFirstSavedMoveOfJumpHoldCanReplay, 500)
{
    horse::JumpRequest request;
    for (int press = 0; press < 10; ++press)
    {
        request.Press();
        if (g.chance(.5))
            request.Press(); // Multiple calls before the same saved move.
        const bool bit = g.chance(.8);
        CHECK(request.Save(bit) == bit);
        for (int frame = 0; frame < 12; ++frame)
        {
            if (g.chance(.75))
                request.Press();
            CHECK(!request.Save(true));
        }
        request.Release();
        CHECK(!request.Save(true));
    }
}

// A low ceiling can land the server again while the rider is still repeating the press, and the
// server can also land after the rider. Either way one press makes one jump.
PROPERTY(repeatedPressJumpsOnce, 1000)
{
    horse::JumpNumber rider, server;
    for (int press = 0; press < 300; ++press)
    {
        rider.Press();
        CHECK(rider.Current != 0 && rider.CanJump());
        int landsIn = g.between(0, 4), jumps = 0;
        bool due = false;
        for (int repeat = 0; repeat < 6; ++repeat, --landsIn)
        {
            if (g.chance(.2))
                continue; // lost
            server.Current = rider.Current;
            if (landsIn > 0)
                continue; // still in the air
            due = true;
            if (server.CanJump())
            {
                server.TookOff();
                ++jumps;
                landsIn = g.between(1, 3);
            }
        }
        CHECK(jumps == int(due));
    }
}

// A correction replays the move that first carried a press; a later repeat of it must not jump again.
TEST(replayedPressDecidesItsJumpAgain)
{
    horse::JumpNumber n;
    n.Press();
    n.TookOff();
    n.Replay(n.Current, false);
    CHECK(!n.CanJump());
    n.Replay(n.Current, true);
    CHECK(n.CanJump()); // The server refused it, or has yet to see it.
    n.TookOff();
    n.Replay(n.Current, false);
    CHECK(!n.CanJump());
    n.Answered(n.Current, true);
    CHECK(!n.CanJump());
    n.Answered(n.Current, false);
    CHECK(n.CanJump());
}

// Holding the button is one press, however often the hold is reported.
TEST(heldButtonIsOnePress)
{
    horse::JumpRequest r;
    CHECK(r.Press());
    CHECK(!r.Press());
    r.Release();
    CHECK(r.Press());
}

PROPERTY(gallopCameraTracksProjectedTravel, 200)
{
    const double angle = g.range(-1.5, 1.5);
    const double projection = std::sin(angle);
    CHECK(riding_probe::gallopLead(projection, true) == 0.);
    CHECK(std::abs(riding_probe::gallopLead(projection, false) - 60. * projection) < 1.e-6);
    CHECK(std::abs(riding_probe::gallopLead(std::sin(16. * 3.14159265 / 180.), false) - 16.54) < .02);
}

PROPERTY(resendOnlyUnpackedJumpEdges, 200)
{
    const bool packed = g.chance(.5), reset = g.chance(.5);
    CHECK(!horse::resendJump(false, packed, reset));
    CHECK(horse::resendJump(true, packed, reset) == !(packed || reset));
}

PROPERTY(correctionsPreserveCameraLead, 100)
{
    const bool teleport = g.chance(.5);
    CHECK(!horse::cameraTeleport(teleport, true));
    CHECK(horse::cameraTeleport(teleport, false) == teleport);
}

PROPERTY(bufferProbeQueuesBeforeCorrectedLanding, 100)
{
    const double rise = g.range(1., 500.);
    CHECK(riding_probe::ownerGap(true) > 2.f && riding_probe::ownerGap(true) < 10.f);
    CHECK(riding_probe::ownerGap(false) == 15.f);
    CHECK(riding_probe::queueBufferPress(false, true, true, rise));
    CHECK(!riding_probe::queueBufferPress(false, true, false, rise));
    CHECK(riding_probe::queueBufferPress(false, true, false, -rise));
}
