#pragma once

#include "CoreMinimal.h"
#include <complex>

namespace Riding
{
inline bool ReducedMotion()
{
    bool Reduced = false;
    GConfig->GetBool(TEXT("Riding"), TEXT("ReducedMotion"), Reduced, GGameUserSettingsIni);
    return Reduced;
}

inline float Ease(float Value, float Target, float Rate, float Dt)
{
    if (Dt <= 0)
        return Value;
    const float Error = (Value - Target) * FMath::Exp(-Rate * Dt);
    return FMath::Abs(Error) < .0001f || Target + Error == Value ? Target : Target + Error;
}

inline float GaitLift(int32 Gait) { return 9.f + 3 * Gait; }

inline float GaitCue(int32 Previous, int32 Next, float Cue, float Dt)
{
    return Previous >= 0 && Previous != Next ? GaitLift(Next) : Ease(Cue, 0, 8, Dt);
}

// Closed-form underdamped response with constant target during this sample.
struct FSpring
{
    float Value = 0, Velocity = 0;

    void Step(float Dt, float Target, float Stiffness, float Drag)
    {
        const float A = Drag * .5f, W = FMath::Sqrt(Stiffness - A * A);
        const float X = Value - Target, Decay = FMath::Exp(-A * Dt);
        float S, C;
        FMath::SinCos(&S, &C, W * Dt);
        Value = Target + Decay * (X * C + (Velocity + A * X) * S / W);
        Velocity = Decay * (Velocity * C - (A * Velocity + Stiffness * X) * S / W);
        if (FMath::Abs(Value - Target) < .00001f && FMath::Abs(Velocity) < .0001f)
            *this = {Target, 0};
    }
};

struct FImpact
{
    FSpring Squash, Dip;
    bool Air = false;
    float FallSpeed = 0;

    void Step(float Dt, bool Falling, float Vz, bool TookOff = false)
    {
        const bool Landing = Air && !Falling;
        const bool Launch = Falling && (TookOff || (!Air && Vz > 0));
        // An edge is first observed NOW. Don't age a fresh impulse by a preceding stall.
        if (Launch)
            Squash = {0, .9f};
        if (Landing)
        {
            const float Strength = FMath::Clamp(FallSpeed / 350.f, .35f, 1.f);
            Squash = {0, -1.4f * Strength};
            Dip = {0, -170 * Strength};
        }
        FallSpeed = Falling ? FMath::Max(FallSpeed, -Vz) : 0;
        Air = Falling;
        Squash.Step(Launch || Landing ? FMath::Min(Dt, .075f) : Dt, 0, 170, 14);
        Dip.Step(Landing ? FMath::Min(Dt, .1f) : Dt, 0, 60, 10);
    }
};

struct FBlend
{
    // Four gaits, jump and reference pose. Retarget from the entire visible mixture.
    float Weights[6] = {0, 0, 0, 0, 0, 1};
    float Start[6] = {};
    int32 Target = 5;
    float Progress = 1, Duration = .3f;
    float InterruptedTime = 0;
    float JumpHeight = 0, JumpTime = 0;

    void Step(int32 Next, float Dt, float Time, float Height)
    {
        if (Next != Target)
        {
            InterruptedTime = Progress < 1 ? InterruptedTime + Progress * Duration : 0;
            FMemory::Memcpy(Start, Weights, sizeof(Start));
            Duration = Next == 4 || Target == 4 ? .12f : .3f;
            Target = Next;
            Progress = 0;
        }
        if (Next == 4)
        {
            JumpTime = Time;
            JumpHeight = Height;
        }
        Progress = FMath::Min(1.f, Progress + Dt / Duration);
        // A chain of retargets must not keep restarting the slow part of
        // smoothstep. Ramp into an ease-out with the same peak slope (1.5).
        const float Running = FMath::SmoothStep(.03f, .10f, InterruptedTime);
        const float Alpha = FMath::Lerp(FMath::SmoothStep(0.f, 1.f, Progress),
                                        1 - FMath::Pow(1 - Progress, 1.5f), Running);
        for (int32 I = 0; I < 6; ++I)
            Weights[I] = Start[I] * (1 - Alpha) + (I == Target ? Alpha : 0);
    }

    float Offset() const { return JumpHeight * Weights[4]; }
    static float PlayRate(float Speed, float Nominal) { return FMath::Min(1.25f, Speed / Nominal); }
};

// Integrate a first-order follower against a linearly moving target. The error
// includes the distance travelled *during* this frame, including a long hitch.
inline double FollowError(double Error, double Travel, double Rate, double Dt)
{
    const double K = Rate * Dt;
    const double Decay = FMath::Exp(-K);
    const double Next = Error * Decay - Travel * (K > 1.e-7 ? (1 - Decay) / K : 1);
    return FMath::Abs(Next) < .0001 ? 0 : Next;
}

struct FFollow
{
    FVector Last = FVector::ZeroVector, Offset = FVector::ZeroVector;
    FVector Lead = FVector::ZeroVector;
    double LastYaw = 0, YawOffset = 0;
    FVector LastTravel = FVector::ZeroVector;
    double LastTurn = 0;
    bool Ready = false;
    bool Teleported = false, AllowLead = false;
    float Reach = 1, CameraLift = 0;
    // Where the chase view leans to get round a tree: degrees sideways, and 1 for
    // along the ground under the branches. X is sideways, Y is down.
    FVector2f Lean = FVector2f::ZeroVector, Want = FVector2f::ZeroVector;
    float LeanHold = 0;
    static constexpr float LeanDrop = 22; // cm the pivot sinks when looking under branches

    bool Step(FVector At, double Yaw, float Dt, bool Reduced)
    {
        const FVector Travel = At - Last;
        const double Turn = FMath::FindDeltaAngleDegrees(LastYaw, Yaw);
        const bool Cut = Teleported || !Ready || (Travel.IsNearlyZero() && FMath::Abs(Turn) > 90) || Travel.Size() > 100 + 1100 * Dt || FMath::Abs(Turn) > 15 + 280 * Dt;
        Teleported = false;
        AllowLead = !Cut && !Reduced;
        Ready = true;
        Last = At;
        LastYaw = Yaw;
        if (Cut || Reduced)
        {
            Offset = FVector::ZeroVector;
            Lead = FVector::ZeroVector;
            YawOffset = 0;
            LastTravel = FVector::ZeroVector;
            if (Cut)
            {
                Reach = 1;
                CameraLift = 0;
                Lean = Want = FVector2f::ZeroVector;
            }
        }
        else
        {
            // Only infer an arc when successive displacement directions follow
            // the yaw. A straight-moving horse can turn independently in air.
            const double Angle = FMath::DegreesToRadians(Turn);
            // The chord of a circular arc points along its midpoint tangent.
            // Use the starting heading until we have a previous chord.
            const double ChordError = LastTravel.SizeSquared2D() < .0001
                ? FMath::DegreesToRadians(FMath::FindDeltaAngleDegrees(Yaw - Turn * .5, Travel.Rotation().Yaw))
                : FMath::Atan2(LastTravel.X * Travel.Y - LastTravel.Y * Travel.X,
                               LastTravel.X * Travel.X + LastTravel.Y * Travel.Y) - (LastTurn + Angle) * .5;
            if (FMath::Abs(Angle) > 1.e-5 && Travel.SizeSquared2D() > .0001 &&
                FMath::Abs(ChordError) < FMath::Abs(Angle) * .1)
            {
                // Integrate a velocity rotating at constant angular speed
                // against the exponential kernel. Normalize by the chord.
                using Complex = std::complex<double>;
                const Complex Spin(0, Angle);
                const double K = 9 * Dt;
                const Complex Rotation = std::exp(Spin);
                const Complex Weight = Spin * (Rotation - FMath::Exp(-K)) / ((K + Spin) * (Rotation - 1.));
                const Complex XY = Complex(Offset.X, Offset.Y) * FMath::Exp(-K) - Complex(Travel.X, Travel.Y) * Weight;
                Offset.X = XY.real();
                Offset.Y = XY.imag();
            }
            else
            {
                Offset.X = FollowError(Offset.X, Travel.X, 9, Dt);
                Offset.Y = FollowError(Offset.Y, Travel.Y, 9, Dt);
            }
            LastTurn = Angle;
            LastTravel = Travel;
            Offset.Z = FollowError(Offset.Z, Travel.Z, 9, Dt);
            Offset = Offset.GetClampedToMaxSize(120);
            YawOffset = FollowError(YawOffset, Turn, 6, Dt);
        }
        return Cut;
    }

    void UpdateLead(FVector Velocity, FVector ViewForward, float Dt, bool Chase)
    {
        if (!AllowLead || !Chase)
        {
            Lead = FVector::ZeroVector;
            return;
        }
        // Pan only across the image plane: moving along the view ray is a
        // dolly, not a reveal of the projected direction of travel.
        const FVector Forward = ViewForward.GetSafeNormal();
        Velocity.Z = 0;
        const double Speed = Velocity.Size();
        const double Amount = FMath::Clamp((Speed - 120.) * (60. / 652.), 0., 60.);
        FVector Desired = Velocity.GetSafeNormal() * Amount;
        Desired -= Forward * FVector::DotProduct(Desired, Forward);
        Lead -= Forward * FVector::DotProduct(Lead, Forward);
        Lead = FMath::Lerp(Lead, Desired, 1. - FMath::Exp(-4. * FMath::Max(0.f, Dt)));
    }

    float Limit(float Safe, float Dt, float Approach = 1)
    {
        // Immediate safety takes priority over damping. Ease out on reveal.
        const float Desired = Approach < Reach ? Approach : Ease(Reach, Approach, 8, Dt);
        Reach = FMath::Min(Safe, FMath::FInterpConstantTo(Reach, Desired, Dt, 4.f));
        return Reach;
    }
};
}
