#include "Features/RideNaqeeb/RidingStressProbe.h"
#include "Features/RideNaqeeb/RidingStressRules.h"
#include "Features/RideNaqeeb/NaqeebAnim.h"
#include "Features/RideNaqeeb/RideNaqeeb.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "InputKeyEventArgs.h"
#include "Pasture.h"

void URidingStressProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    if (!Started && GetWorld()->GetSubsystem<URidingStressProbeFeature>())
    {
        Started = true;
        FWorldDelegates::OnWorldPostActorTick.AddUObject(this, &URidingStressProbe::Sample);
    }
}

void URidingStressProbe::Sample(UWorld* World, ELevelTick TickType, float Dt)
{
    if (World != GetWorld() || !IsRegistered() || Time >= 18)
        return;
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    auto* PC = Cast<APlayerController>(Horse->GetController());
    auto* Mesh = Horse->FindComponentByClass<UNaqeebMesh>();
    auto* Anim = Mesh ? Cast<UNaqeebAnim>(Mesh->GetAnimInstance()) : nullptr;
    if (!PC || !PC->PlayerCameraManager || !Anim)
        return Fail(TEXT("Missing rider, view or animated pose"));

    auto Edge = [&](double At) { return Time < At && At <= Time + Dt; };
    auto Key = [&](FKey K, double Start, double End)
    {
        if (Edge(Start))
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(K, IE_Pressed, 1));
        if (Edge(End))
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(K, IE_Released, 0));
    };
    if (World->GetMapName() == TEXT("PineTrail"))
    {
        // The second jump approaches the building at X=1790 in the south
        // lane. Check for a suspended fall before steering can free it.
        Key(EKeys::Four, 2, 2.02);
        Key(EKeys::W, 4, 11);
        Key(EKeys::SpaceBar, 6, 6.05);
        Key(EKeys::SpaceBar, 6.15, 6.20);
        Key(EKeys::SpaceBar, 8, 8.05);
        Key(EKeys::SpaceBar, 8.78, 8.82);
        Key(EKeys::SpaceBar, 8.96, 9.01);
        Key(EKeys::D, 10.5, 11);
        const FVector Location = Horse->GetActorLocation();
        if (Time > 8 && Time < 8.7)
            BufferedRise = FMath::Max(BufferedRise, Location.Z - 90.15);
        if (Time > 8.7 && Time < 10.5 && Horse->GetCharacterMovement()->IsMovingOnGround())
            Landed = true;
        if (Edge(10.45))
        {
            const FString Result = FString::Printf(TEXT("PineTrail approach %s, rise %.1f, landed %d, vertical speed %.1f"),
                *Location.ToString(), BufferedRise, Landed, Horse->GetVelocity().Z);
            if (Landed && BufferedRise > 70 && Location.X > 1500 && Horse->GetVelocity().Z > -700)
                Pass(Result);
            else
                Fail(Result);
        }
        Time += Dt;
        return;
    }
    Key(EKeys::Four, .5, .55);
    Key(EKeys::One, 1, 1.02);
    Key(EKeys::Four, 1, 1.02);
    for (int I = 0; I < 20; ++I)
    {
        const double At = 2 + .03 * I;
        Key(I % 2 ? EKeys::Four : EKeys::Two, At, At + .014);
    }
    const auto& Pose = Anim->Pose;
    if (Time >= 1 && Time < 3.5 && Cues < 22)
    {
        const float Expected = Cues == 0 ? 9 : Cues % 2 ? 18 : 12;
        if (Pose.TailLift == Expected)
            ++Cues;
    }
    Key(EKeys::W, 4, 11);
    const FVector At = Horse->GetActorLocation();
    const FVector Eye = PC->PlayerCameraManager->GetCameraLocation();
    if (Time > 5.35 && Time < 5.98)
    {
        // Anchor in view space, independent of resolution and headless rendering.
        const FVector Relative = PC->PlayerCameraManager->GetCameraRotation().UnrotateVector(At - Eye);
        const double Lag = Riding::ReducedMotion() ? 0 : AHorseRunner::GaitSpeed(EHorseGait::Gallop) / 9.;
        const FRotator View(-16, Horse->RidingInput.Mouse ? 0 : 28, 0);
        const FVector Travel = View.UnrotateVector(FVector::ForwardVector);
        FVector Expected = View.UnrotateVector(FVector(Lag, 0, -38)) + FVector(570, 0, 0);
        Expected.Y -= riding_probe::gallopLead(Travel.Y, Riding::ReducedMotion());
        Expected.Z -= riding_probe::gallopLead(Travel.Z, Riding::ReducedMotion());
        ArmError = FMath::Max(ArmError, FVector::Dist(Relative, Expected));
        Stalled |= Dt > .15f;
    }
    if (Edge(5.55))
        FPlatformProcess::Sleep(.18f);

    Key(EKeys::SpaceBar, 8, 8.05);
    Key(EKeys::SpaceBar, 8.78, 8.82);
    Key(EKeys::SpaceBar, 8.96, 9.01);
    if (Time > 8.7 && Time < 9 && !Horse->GetCharacterMovement()->IsFalling())
        Landed = true;
    if (Time > 9 && Time < 10.5)
    {
        Spun |= Pose.HeadSpin > 180;
        BufferedRise = FMath::Max(BufferedRise, At.Z - 90.15);
    }
    Time += Dt;
    if (Time >= 18)
    {
        const bool Rest = Pose.Weights[5] == 1 && !Pose.HeadSpin && !Pose.TailLift && !Pose.TailSwing &&
                          Mesh->GetRelativeScale3D() == FVector::OneVector && PC->PlayerCameraManager->GetFOVAngle() == 90 &&
                          FMath::Abs(FVector::Dist(Eye, At + Horse->GetBoom()->TargetOffset) - 570) < .01;
        const FString Result = FString::Printf(TEXT("%d/22 gait cues, stall %d, anchor error %.3f cm, landing %d, boost %.1f cm, spin %d, rest %d"),
            Cues, Stalled, ArmError, Landed, BufferedRise, Spun, Rest);
        if (Cues == 22 && Stalled && ArmError < 2 && Landed && BufferedRise > 180 && Spun && Rest)
            Pass(Result);
        else
            Fail(Result);
    }
}
