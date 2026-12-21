#pragma once
#include <algorithm>
#include <cmath>

namespace paddocktoys
{
// X is measured from the iron pivot. Positive pitch raises the forward end.
// Integrate the angular spring and gravity in small steps even when a frame stalls.
inline void rock(double& pitch, double& speed, double moment, double seconds)
{
    for (double left = std::min(seconds, .10); left > 0; left -= 1. / 120.)
    {
        const double dt = std::min(left, 1. / 120.);
        speed = std::clamp(speed + (-12 * pitch - 2.6 * speed - 52 * moment) * dt, -94., 94.);
        pitch += dt * speed;
        if (std::abs(pitch) >= 10)
        {
            pitch = std::copysign(10., pitch);
            if (pitch * speed > 0)
                speed *= -.06;
        }
    }
}

// Convert a landing's angular impulse to upward velocity on the opposite arm.
// The hard stop absorbs the impulse if the struck end is already on the ground.
inline double launch(double arm, double incoming, double pitch, double loadArm, bool hay)
{
    if (arm * loadArm >= 0 || incoming < 170 || std::abs(arm) < 110)
        return 0;
    const double travel = std::clamp((10 + std::copysign(1., arm) * pitch) / 8., 0., 1.);
    const double gain = std::abs(arm * loadArm) / (340. * 340.) * (hay ? 1.65 : 1.2);
    return std::min(hay ? 740. : 515., incoming * gain * travel);
}
} // namespace paddocktoys
