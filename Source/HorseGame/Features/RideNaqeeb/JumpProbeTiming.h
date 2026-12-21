#pragma once

namespace riding_probe
{
// With a short ceiling or forced corrections the first airborne frame
// can be the only opportunity to queue input before a corrected landing.
inline bool queueBufferPress(bool authority, bool higherCeiling, bool corrections, double verticalSpeed)
{
    return authority || !higherCeiling || corrections || verticalSpeed <= 0;
}
}
