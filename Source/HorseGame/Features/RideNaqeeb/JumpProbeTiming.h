#pragma once

namespace riding_probe
{
// At 30 Hz a 15 cm jump can outlast the 150 ms buffer after an
// early press. Keep a mismatch with the server's 2 cm ceiling.
inline float ownerGap(bool corrections)
{
    return corrections ? 9.f : 15.f;
}

// With a short ceiling or forced corrections the first airborne frame
// can be the only opportunity to queue input before a corrected landing.
inline bool queueBufferPress(bool authority, bool higherCeiling, bool corrections, double verticalSpeed)
{
    return authority || !higherCeiling || corrections || verticalSpeed <= 0;
}
}
