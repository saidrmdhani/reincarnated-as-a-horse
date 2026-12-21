// Gaits, jump and turning: the horse's gameplay tuning, in plain C++ so it runs without Unreal.
// The single definition; AHorseRunner reads it and HorseGame.Foundation.RulesMatchEngine checks the
// engine still agrees. Kept apart from the body and the movement timing so that retuning a gait only
// reruns the checks that read gaits. Native tests: Tools/check Foundation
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

// Tightest circle a horse can ride at a gait while turning at the full rate.
inline double turningRadius(Gait g)
{
    return double(speed(g)) / (double(kTurnRateDeg) * 3.14159265358979323846 / 180.0);
}

} // namespace horse
