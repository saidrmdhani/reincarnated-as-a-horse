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

// Observe real airborne frames, not transient movement-mode changes during
// saved-move replay. A small cooldown suppresses correction echoes.
struct FLanding
{
    float AirSeconds = 0, FallSpeed = 0;
    double LastLanding = -100;

    void ResetAir() { AirSeconds = FallSpeed = 0; }
    void Observe(float Delta, float VerticalSpeed)
    {
        if (!FMath::IsFinite(Delta) || !FMath::IsFinite(VerticalSpeed))
            return;
        AirSeconds += FMath::Clamp(Delta, 0.f, .1f);
        FallSpeed = FMath::Max(FallSpeed, -VerticalSpeed);
    }
    float Land(double Now, bool bReplaying = false)
    {
        const float Speed = FallSpeed, Duration = AirSeconds;
        ResetAir();
        // Replayed movement is historical, not another physical impact. Drop
        // its accumulated samples without restarting the real-landing cooldown.
        if (bReplaying || !FMath::IsFinite(Now) || Duration < .1f || Speed < 150.f || Now - LastLanding < .3)
            return 0;
        LastLanding = Now;
        return FMath::Clamp((Speed - 150.f) / 650.f, .2f, 1.f);
    }
};
}
