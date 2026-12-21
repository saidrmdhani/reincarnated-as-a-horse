// The fixed rail's geometry and the jump that clears it, in plain C++ so it runs without Unreal.
// RailFixture.h re-exports these for Unreal code. Native tests: Tools/check Foundation
#pragma once

#include <cmath>
#include <optional>

namespace rail
{
inline constexpr float kLength = 300.f;   // along Y
inline constexpr float kHeight = 60.f;    // top of the box above the ground
inline constexpr float kThickness = 10.f; // along X

// Rail-space X range (negative is before the rail) in which a horse moving at `speed` can take off
// and keep a capsule of `radius` at least `margin` above the rail while it overlaps the rail.
struct Window
{
    float earliest, latest;
};
inline std::optional<Window> takeoffWindow(float speed, float jumpZVelocity, float gravityZ, float radius, float margin)
{
    // Capsule bottom height h(t) = jumpZVelocity t + gravityZ t^2 / 2 stays above the rail between t1 and t2.
    const float a = gravityZ / 2, b = jumpZVelocity, c = -(kHeight + margin);
    const float discriminant = b * b - 4 * a * c;
    if (gravityZ >= 0 || discriminant <= 0)
        return std::nullopt;
    const float t1 = (-b + std::sqrt(discriminant)) / (2 * a);
    const float t2 = (-b - std::sqrt(discriminant)) / (2 * a);
    // The capsule must not reach the near face before t1 and must pass the far face by t2.
    const float reach = kThickness / 2 + radius;
    const Window w{reach - speed * t2, -reach - speed * t1};
    if (w.earliest > w.latest)
        return std::nullopt;
    return w;
}
} // namespace rail
