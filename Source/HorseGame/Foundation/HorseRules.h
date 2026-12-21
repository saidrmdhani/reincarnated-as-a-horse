// The horse's rules, in plain C++ so they run without Unreal: gaits and body (included below), movement
// timing, saved-move inputs and the jump buffer. The single definition; Unreal and probes call it.
// Native tests: Tools/check Foundation
#pragma once

#include "Foundation/HorseBody.h"
#include "Foundation/HorseGaits.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace horse
{
// Ground and air moves are split into substeps of at most 1/240 s.
inline constexpr float kSubstepHz = 240.f;
inline constexpr int kMaxSubsteps = 120;
inline int substeps(float delta)
{
    const int n = int(std::ceil(delta * kSubstepHz - 1.e-4f));
    return std::clamp(n, 1, kMaxSubsteps);
}

// Splits a hitch before prediction so the server replays the same travel.
inline constexpr int kMaxHitchSplits = 8;
inline int hitchSplits(float delta, float limit)
{
    if (!(limit > 1.e-8f))
        return 1;
    return std::clamp(int(std::ceil(delta / limit)), 1, kMaxHitchSplits);
}

// Per-move inputs packed into the saved move's compressed flags. Bits 4-5 carry the gait (they
// are FLAG_Custom_0 and _1); FLAG_Custom_2 and _3 carry steering left and right. Left and right together
// cannot come from the keys, so both bits mean the horse faces the controller instead.
inline constexpr uint8_t kGaitShift = 4, kGaitMask = 3, kSteerLeft = 0x40, kSteerRight = 0x80;
static_assert(kGaitCount <= kGaitMask + 1, "gaits must fit the two compressed-flag bits");

inline constexpr uint8_t encodeInputs(Gait g, int steering, bool faceController = false)
{
    return uint8_t((uint8_t(g) << kGaitShift) |
                   (faceController ? kSteerLeft | kSteerRight : steering < 0 ? kSteerLeft : steering > 0 ? kSteerRight : 0));
}
inline constexpr Gait decodeGait(uint8_t flags) { return Gait((flags >> kGaitShift) & kGaitMask); }
inline constexpr int decodeSteering(uint8_t flags) { return int(!!(flags & kSteerRight)) - int(!!(flags & kSteerLeft)); }
inline constexpr bool decodeFaceController(uint8_t flags) { return (flags & kSteerLeft) && (flags & kSteerRight); }

// Only resend a previous press. A pending move already travels in this packet.
inline bool resendJump(bool fresh, bool alreadyPacked, bool beforeReset)
{
    return fresh && !alreadyPacked && !beforeReset;
}

inline bool cameraTeleport(bool teleport, bool correcting)
{
    return teleport && !correcting;
}

// UE clears its jump bit between frames even while the caller keeps holding.
// Only the initiating saved move may replay a takeoff after a correction.
struct JumpRequest
{
    bool Held = false, Pending = false;
    void Press()
    {
        Pending |= !Held;
        Held = true;
    }
    void Release() { Held = Pending = false; }
    bool Save(bool jumpBit)
    {
        const bool fresh = Pending && jumpBit;
        Pending = false;
        return fresh;
    }
};

// A jump press is sampled after this frame's input interval but before its movement. Both the
// press-to-poll and press-to-landing intervals must fit inside the buffer.
struct JumpBuffer
{
    static constexpr float kWindow = .15f;
    float InputLeft = 0, MovementLeft = 0;
    bool Consume(bool Pressed, bool Grounded, float Dt, bool Active = true)
    {
        if (!Active)
        {
            InputLeft = MovementLeft = 0;
            return false;
        }
        if (Pressed)
            InputLeft = MovementLeft = kWindow;
        else
            InputLeft = std::max(0.f, InputLeft - Dt);
        if (!Grounded)
        {
            MovementLeft = std::max(0.f, MovementLeft - Dt);
            return false;
        }
        const bool Queued = std::min(InputLeft, MovementLeft) > 1.e-8f;
        InputLeft = MovementLeft = 0;
        return Queued;
    }
};
} // namespace horse
