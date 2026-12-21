#pragma once

#include "CoreMinimal.h"

class APlayerController;

// Camera angles stay local. Only the facing yaw (controller rotation), gait and
// normalized acceleration travel with the character's ordinary network moves.
struct FRidingInput
{
    enum class EView : uint8 { Chase, Eyes, Front };
    EView View = EView::Chase;
    float Pitch = -16, Orbit = 0, Zoom = 570, Distance = 570;
    bool Mouse = false, Facing = false, Gamepad = false;
    TOptional<uint8> BeforeModifier;

    static bool Classic()
    {
        bool Value = false;
        GConfig->GetBool(TEXT("Riding"), TEXT("Classic"), Value, GGameUserSettingsIni);
        return Value;
    }

    static bool Active(const APlayerController* Player);

    static float StickDeadZone()
    {
        float Value = .18f;
        GConfig->GetFloat(TEXT("Riding"), TEXT("StickDeadZone"), Value, GGameUserSettingsIni);
        return FMath::IsFinite(Value) ? FMath::Clamp(Value, .05f, .4f) : .18f;
    }

    static float StickLookSpeed()
    {
        float Value = 1.f;
        GConfig->GetFloat(TEXT("Riding"), TEXT("StickLookSpeed"), Value, GGameUserSettingsIni);
        return FMath::IsFinite(Value) ? FMath::Clamp(Value, .5f, 2.f) : 1.f;
    }

    static bool InvertStickLook()
    {
        bool Value = false;
        GConfig->GetBool(TEXT("Riding"), TEXT("InvertStickLook"), Value, GGameUserSettingsIni);
        return Value;
    }

    // Radial dead zone keeps diagonals even and suppresses drift without an
    // abrupt jump in speed at the edge of the dead zone.
    static FVector2D Stick(FVector2D Raw, float DeadZone, float Exponent = 1.f)
    {
        if (!FMath::IsFinite(Raw.X) || !FMath::IsFinite(Raw.Y))
            return FVector2D::ZeroVector;
        DeadZone = FMath::IsFinite(DeadZone) ? FMath::Clamp(DeadZone, 0.f, .95f) : .18f;
        Exponent = FMath::IsFinite(Exponent) ? FMath::Clamp(Exponent, .1f, 4.f) : 1.f;
        const double Length = Raw.Size();
        if (Length <= DeadZone)
            return FVector2D::ZeroVector;
        const float Magnitude = FMath::Pow(float(FMath::Clamp((Length - DeadZone) / (1 - DeadZone), 0., 1.)), Exponent);
        return Raw / Length * Magnitude;
    }

    void Cycle()
    {
        View = EView((uint8(View) + 1) % 3);
    }

    void Look(float& Yaw, float X, float Y, float Wheel, bool Free, float Dt)
    {
        if (Free)
            Orbit = FRotator::NormalizeAxis(Orbit + X);
        else
        {
            Yaw = FRotator::NormalizeAxis(Yaw + X);
            Orbit *= FMath::Exp(-16.f * Dt);
            if (FMath::Abs(Orbit) < .05f)
                Orbit = 0;
        }
        Pitch = FMath::Clamp(Pitch + Y, -75.f, 55.f);
        Zoom = FMath::Clamp(Zoom - Wheel * 55.f, 260.f, 1000.f);
        Distance = FMath::Lerp(Zoom, Distance, FMath::Exp(-14.f * Dt));
    }

    static FVector Direction(float Yaw, int Forward, int Right)
    {
        return FRotator(0, Yaw, 0).RotateVector(FVector(Forward, Right, 0).GetSafeNormal());
    }
};
