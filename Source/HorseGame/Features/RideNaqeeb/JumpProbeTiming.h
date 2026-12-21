#pragma once

namespace riding_probe
{
// The 15 cm fixture can keep the owner airborne for 200 ms. Queue
// near the apex so next frame's sample fits the 150 ms input buffer.
inline bool queueBufferPress(bool authority, bool higherCeiling, bool corrections, double verticalSpeed, double airTime)
{
    if (authority || !higherCeiling)
        return true;
    return corrections ? airTime >= 0.060 : verticalSpeed <= 0;
}
}
