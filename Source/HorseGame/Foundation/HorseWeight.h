// How 500 kg of horse gathers and loses speed, in plain C++ so it runs without Unreal.
// Everything here is a pure function of what a saved move already carries (speed, gait, input and the
// ground), so prediction, the server and replay agree without extra state. URidingMovement calls it
// inside each fixed physics substep. Native tests: Tools/check Foundation
#pragma once

#include "Foundation/HorseGaits.h"

#include <algorithm>
#include <cmath>

namespace horse
{
// Share of the engine's acceleration limit a horse can push with. The hindquarters drive hardest from
// a stand, so the first stride answers at once; each further metre per second is harder won.
inline constexpr float kPushAtRest = .80f, kPushAtGallop = .40f;

// Braking in cm/s^2: a floor, plus a part that grows with speed as the hind legs dig in. Letting go at
// a gallop slows the horse at once and stops it in about two metres and seven tenths of a second.
inline constexpr float kBrakeFloor = 500.f, kBrakePerSpeed = 2.2f;
// Pulling against the motion brakes harder than letting go.
inline constexpr float kReinBack = 1.3f;
// Below this speed an opposing input turns the horse round instead of braking it.
inline constexpr float kReinSpeed = 90.f;

// Turning costs speed on its own: the engine swings the velocity round along a chord, and the weaker push
// of a fast horse cannot replace all of it. A full turn settles near three quarters of a gallop.

// Yaw while the body follows the rider's view, in degrees per second. The hooves have to step round
// under a standing horse, and a gallop sweeps wider than a trot.
inline constexpr float kSwingAtRest = 380.f, kSwingAtGallop = 215.f;

// How much of gravity along the ground the horse feels, and how much a climb slows it.
inline constexpr float kSlopeShare = .5f, kClimbCost = .55f;

inline float pace(float speed) { return std::clamp(speed / kGaitSpeed[kGaitCount - 1], 0.f, 1.f); }

// The sine of the ground's rise along the direction of travel, from the dot product of the floor's
// normal with that direction. Positive climbs.
inline float climb(float normalAlongTravel) { return std::clamp(-normalAlongTravel, -.7f, .7f); }

// Scales the input's acceleration at this speed on this ground.
inline float push(float speed, float rise = 0)
{
    const float level = kPushAtRest + (kPushAtGallop - kPushAtRest) * pace(speed);
    return std::max(.12f, level * (1.f - kSlopeShare * std::max(rise, 0.f)));
}

// The same push averaged over a step in which the horse gathers speed, so any step size agrees.
inline float push(float speed, float rise, float limit, float dt)
{
    const float gathered = limit * push(speed, rise) * dt;
    return .5f * (push(speed, rise) + push(speed + gathered, rise));
}

// The engine turns the velocity by friction * dt each step. This friction makes that the exact decay.
inline float steady(float friction, float dt) { return dt > 1e-5f ? (1.f - std::exp(-friction * dt)) / dt : friction; }

inline float brake(float speed, float rise = 0, bool opposed = false)
{
    const float level = (kBrakeFloor + kBrakePerSpeed * std::max(speed, 0.f)) * (opposed ? kReinBack : 1.f);
    return std::max(250.f, level - kSlopeShare * kDefaultGravityZ * rise);
}

inline float swing(float speed) { return kSwingAtRest + (kSwingAtGallop - kSwingAtRest) * pace(speed); }

// Share of a gait's speed the horse keeps on a climb. It never outruns the gait downhill.
inline float climbSpeed(float rise) { return 1.f - kClimbCost * std::max(rise, 0.f); }

// An input that pulls against the motion brakes first.
inline bool opposes(float inputAlongTravel, float speed) { return speed > kReinSpeed && inputAlongTravel < -.5f; }

// The speed after braking for dt. Exact for the part that grows with speed, so any step size agrees.
inline float slowed(float speed, float dt, float rise = 0, bool opposed = false)
{
    if (!(speed > 0.f) || !(dt > 0.f))
        return std::max(speed, 0.f);
    const float k = kBrakePerSpeed * (opposed ? kReinBack : 1.f);
    const float floor = std::max(250.f, brake(0, rise, opposed));
    const float left = (speed + floor / k) * std::exp(-k * dt) - floor / k;
    return left < 1.f ? 0.f : left;
}

// Ground the horse still covers if it lets go at this speed.
inline float stopping(float speed)
{
    const float k = kBrakePerSpeed, floor = kBrakeFloor;
    return speed > 0.f ? (speed - floor / k * std::log1p(speed * k / floor)) / k : 0.f;
}
} // namespace horse
