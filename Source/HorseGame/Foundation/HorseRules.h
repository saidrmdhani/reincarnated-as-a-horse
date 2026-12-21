// The horse's gameplay rules, in plain C++ so they run without Unreal.
//
// This is the only definition. AHorseRunner, URidingMovement, probes and tests read these values;
// HorseGame.Foundation.RulesMatchEngine checks that the engine-side defaults still agree.
// Native tests: Tools/check Foundation
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace horse
{
enum class Gait : uint8_t { Walk, Trot, Canter, Gallop };
inline constexpr int kGaitCount = 4;

// Maximum ground speed in Unreal units per second, from Naqeeb's stride distances at 30 fps.
inline constexpr float kGaitSpeed[kGaitCount] = {153.f, 348.f, 486.67f, 772.f};

inline constexpr float speed(Gait g)
{
    const int i = int(g);
    return kGaitSpeed[i < kGaitCount ? i : kGaitCount - 1];
}

inline constexpr float kJumpZVelocity = 420.f;  // cm/s
inline constexpr float kTurnRateDeg = 270.f;    // yaw degrees per second while oriented to movement
inline constexpr float kSteerDeg = 45.f;        // A and D steer this far off the facing
inline constexpr float kDefaultGravityZ = -980.f;

// The movement capsule is the engine's character default. It handles floor, steps and jump
// clearance only; it is NOT the horse's body. Use reach() for anything that touches the body.
inline constexpr float kCapsuleRadius = 34.f;
inline constexpr float kCapsuleHalfHeight = 88.f;
inline constexpr float kMaxStepHeight = 45.f;

// Oriented boxes swept by URidingMovement, relative to the capsule centre: the long torso above
// a 60 cm rail and the shorter stance of the legs below it. Extents are half sizes.
struct BodyPart
{
    double offsetZ;
    double ex, ey, ez; // forward, right, up
};
inline constexpr BodyPart kBody[] = {
    {46, 156, 42, 66},
    {-32, 85, 28, 10},
};

// Distance from the capsule centre to the body's furthest point along a horizontal unit axis,
// when the horse faces `yawDeg` (0 = +X). The fence and trunk stops are measured with this.
inline double reach(double yawDeg, double axisDeg)
{
    const double a = (axisDeg - yawDeg) * 3.14159265358979323846 / 180.0;
    const double along = std::fabs(std::cos(a)), across = std::fabs(std::sin(a));
    double best = 0;
    for (const BodyPart& p : kBody)
        best = std::max(best, along * p.ex + across * p.ey);
    return best;
}

// The same, given the horse's forward and right components along the axis.
inline double reachAlong(double forwardDotAxis, double rightDotAxis)
{
    double best = 0;
    for (const BodyPart& p : kBody)
        best = std::max(best, std::fabs(forwardDotAxis) * p.ex + std::fabs(rightDotAxis) * p.ey);
    return best;
}

inline constexpr double headOnReach() { return kBody[0].ex > kBody[1].ex ? kBody[0].ex : kBody[1].ex; }
inline constexpr double halfWidth() { return kBody[0].ey > kBody[1].ey ? kBody[0].ey : kBody[1].ey; }

// Height above the ground of a body part's bottom and top, with the capsule resting on the ground.
inline constexpr double partBottom(const BodyPart& p) { return kCapsuleHalfHeight + p.offsetZ - p.ez; }
inline constexpr double partTop(const BodyPart& p) { return kCapsuleHalfHeight + p.offsetZ + p.ez; }

// Horizontal distance between the capsule centre and a sphere's centre (radius r, centre `centreZ`
// above the ground) when a horse riding straight at it first touches it with any part of its body or
// its capsule. 0 when nothing can touch it. Probes that wait for a horse to stop against a boulder
// use this instead of the capsule radius.
inline double sphereContact(double r, double centreZ)
{
    auto gap = [](double z, double lo, double hi) { return z < lo ? lo - z : z > hi ? z - hi : 0.0; };
    double best = 0;
    for (const BodyPart& p : kBody)
    {
        const double dz = gap(centreZ, partBottom(p), partTop(p));
        if (dz < r)
            best = std::max(best, p.ex + std::sqrt(r * r - dz * dz));
    }
    const double dz = gap(centreZ, kCapsuleRadius, 2 * kCapsuleHalfHeight - kCapsuleRadius);
    const double rr = r + kCapsuleRadius;
    if (dz < rr)
        best = std::max(best, std::sqrt(rr * rr - dz * dz));
    return best;
}

// Box extents that enclose a part at every yaw within halfAngle of the middle rotation.
struct Extents2
{
    double x, y;
};
inline Extents2 sweptExtents(double ex, double ey, double halfAngleRad)
{
    const double s = std::sin(halfAngleRad);
    return {ex + s * ey, ey + s * ex};
}

// Tightest circle a horse can ride at a gait while turning at the full rate.
inline double turningRadius(Gait g)
{
    return double(speed(g)) / (double(kTurnRateDeg) * 3.14159265358979323846 / 180.0);
}

// Ground and air moves are split into substeps of at most 1/240 s.
inline constexpr float kSubstepHz = 240.f;
inline constexpr int kMaxSubsteps = 120;
inline int substeps(float delta)
{
    const int n = int(std::ceil(delta * kSubstepHz - 1.e-4f));
    return std::clamp(n, 1, kMaxSubsteps);
}

// Splits a hitch before prediction so the server replays the same travel.
inline constexpr int kMaxHitchSplits = 8;
inline int hitchSplits(float delta, float limit)
{
    if (!(limit > 1.e-8f))
        return 1;
    return std::clamp(int(std::ceil(delta / limit)), 1, kMaxHitchSplits);
}

// Per-move inputs packed into the saved move's compressed flags. Bits 4-5 carry the gait (they
// are FLAG_Custom_0 and _1); FLAG_Custom_2 and _3 carry steering left and right.
inline constexpr uint8_t kGaitShift = 4, kGaitMask = 3, kSteerLeft = 0x40, kSteerRight = 0x80;
static_assert(kGaitCount <= kGaitMask + 1, "gaits must fit the two compressed-flag bits");

inline constexpr uint8_t encodeInputs(Gait g, int steering)
{
    return uint8_t((uint8_t(g) << kGaitShift) | (steering < 0 ? kSteerLeft : steering > 0 ? kSteerRight : 0));
}
inline constexpr Gait decodeGait(uint8_t flags) { return Gait((flags >> kGaitShift) & kGaitMask); }
inline constexpr int decodeSteering(uint8_t flags) { return int(!!(flags & kSteerRight)) - int(!!(flags & kSteerLeft)); }

// A jump press is sampled after this frame's input interval but before its movement. Both the
// press-to-poll and press-to-landing intervals must fit inside the buffer.
struct JumpBuffer
{
    static constexpr float kWindow = .15f;
    float InputLeft = 0, MovementLeft = 0;
    bool Consume(bool Pressed, bool Grounded, float Dt)
    {
        if (Pressed)
            InputLeft = MovementLeft = kWindow;
        else
            InputLeft = std::max(0.f, InputLeft - Dt);
        if (!Grounded)
        {
            MovementLeft = std::max(0.f, MovementLeft - Dt);
            return false;
        }
        const bool Queued = std::min(InputLeft, MovementLeft) > 1.e-8f;
        InputLeft = MovementLeft = 0;
        return Queued;
    }
};
} // namespace horse
