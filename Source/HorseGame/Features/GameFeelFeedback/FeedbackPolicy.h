#pragma once

#include "CoreMinimal.h"

namespace GameFeelFeedback
{
inline float ClampStrength(float Value)
{
    return FMath::IsFinite(Value) ? FMath::Clamp(Value, 0.f, 1.f) : .75f;
}

inline float Strength()
{
    float Value = .75f;
    GConfig->GetFloat(TEXT("Feedback"), TEXT("Rumble"), Value, GGameUserSettingsIni);
    return ClampStrength(Value);
}

// Observe the final movement state of each frame. Corrections and saved-move
// replay can cross the ground several times before that final state is known.
struct FLanding
{
    float AirSeconds = 0, FallSpeed = 0;
    double LastLanding = -100;
    bool bObservedFalling = false;

    void ResetAir() { AirSeconds = FallSpeed = 0; bObservedFalling = false; }
    void Observe(float Delta, float VerticalSpeed)
    {
        if (!FMath::IsFinite(Delta) || !FMath::IsFinite(VerticalSpeed))
            return;
        AirSeconds += FMath::Clamp(Delta, 0.f, .1f);
        FallSpeed = FMath::Max(FallSpeed, -VerticalSpeed);
    }
    float Land(double Now)
    {
        const float Speed = FallSpeed, Duration = AirSeconds;
        ResetAir();
        if (!FMath::IsFinite(Now) || Duration < .1f || Speed < 150.f || Now - LastLanding < .3)
            return 0;
        LastLanding = Now;
        return FMath::Clamp((Speed - 150.f) / 650.f, .2f, 1.f);
    }

    float ObserveFrame(float Delta, float VerticalSpeed, bool bFalling, bool bGrounded, double Now)
    {
        if (bFalling)
        {
            bObservedFalling = true;
            Observe(Delta, VerticalSpeed);
            return 0;
        }
        if (bGrounded && bObservedFalling)
            return Land(Now);
        ResetAir();
        return 0;
    }
};
}
