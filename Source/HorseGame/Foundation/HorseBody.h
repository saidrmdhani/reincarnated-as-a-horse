// The horse's body: the capsule the engine moves and the boxes URidingMovement sweeps, and every
// distance derived from them. Probes and generators measure contact with these, never the capsule
// radius alone (#76, #79). Native tests: Tools/check Foundation
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace horse
{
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

} // namespace horse
