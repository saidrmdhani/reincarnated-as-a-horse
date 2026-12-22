#pragma once
// Which stride Naqeeb is in, in plain C++. The rider picks a top gait; the horse works up to it and
// comes back down through the strides its real speed calls for.
#include "Foundation/HorseGaits.h"

#include <algorithm>
#include <cmath>

namespace ride
{
// Share of a stride that a hoof spends on the ground in each clip.
inline constexpr double kStance[4] = {.68, .5, .39, .33};

// The stride for a speed, never above the chosen gait. `now` is the current stride, or -1 from a stand.
inline int strideFor(double speed, int chosen, int now, double gaining)
{
    // A horse asked for speed strikes off in a canter; the short trot and walk would only blur past.
    if (gaining > 500 && chosen >= 2)
        return chosen == 3 && speed > horse::kGaitSpeed[2] * (now == 3 ? 1.05 : 1.16) ? 3 : 2;
    if (gaining > 500 && chosen == 1)
        return 1;
    int stride = 0;
    // Each stride stretches a little before the next takes over, and lets go later on the way down.
    while (stride < chosen && speed > horse::kGaitSpeed[stride] * (stride < now ? 1.03 : 1.17))
        ++stride;
    return stride;
}
} // namespace ride
