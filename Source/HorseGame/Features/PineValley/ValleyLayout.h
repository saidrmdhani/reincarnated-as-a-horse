// Pine Valley's trail and buildings in plain C++, matching Tools/PineValley/model.py after the FBX
// import mirrors Blender's Y axis. Unreal code and probes read these; Tools/check DateGrove/route rides them.
#pragma once

#include <cmath>

namespace pinevalley
{
// Centre line of the trail in Unreal units. Float maths, as the game has always computed it.
inline float trailY(float x)
{
    const float metres = x / 100.f;
    if (metres < 4)
        return 0;
    const float s = std::sin((metres - 4) * 0.095f);
    return -600.f * (s * s);
}

inline constexpr float kTrailClear = 250; // Nothing grows within this of the trail's centre.
inline constexpr float kStreamFrom = -700, kStreamTo = -100; // The shallow channel under the bridge.

struct Building
{
    float x, y;
    float half; // Half the width of the square that holds its solid parts.
};
// Three cabins (6 x 6 m walls under a 7 m roof) and the mill above the hairpin (2.57 m base radius).
inline constexpr Building kBuildings[] = {{1700, 500, 350}, {3000, -1300, 350}, {-3600, -600, 350}, {2200, -60, 260}};
inline constexpr float kBuildingClear = 450; // Nothing grows within this of a building's centre.
} // namespace pinevalley
