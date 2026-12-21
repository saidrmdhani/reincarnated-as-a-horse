#include "Features/PaddockFlop/PaddockFlop.h"

#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "Features/PaddockField/PaddockField.h"
#include "Features/ConsentingPassengers/ConsentingPassengers.h"
#include "Features/PaddockFlop/FlopMotion.h"
#include "Features/PaddockFlop/FlopOrder.h"
#include "Features/PaddockMouth/PaddockMouth.h"
#include "Features/PaddockMouth/PaddockControls.h"
#include "Features/PaddockMouth/PaddockRules.h"
#include "Features/RideNaqeeb/RideNaqeeb.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Features/PaddockFlop/PaddockFlopRecoveryOrderProbe.h"
#include "Foundation/HorseBody.h"
#endif

bool FPaddockPostureState::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
    uint8 Value = uint8(Posture);
    Ar.SerializeBits(&Value, 3);
    Ar.SerializeIntPacked(Recovery);
    Ar << Flops;
    if (Ar.IsLoading())
        Posture = EPaddockPosture(Value);
    bOutSuccess = !Ar.IsError();
    return true;
}

void UPaddockFlopFeature::HorseReady(AHorseRunner& Horse)
{
    AddReplicatedComponent<UPaddockFlop>(Horse);
}

UPaddockFlop::UPaddockFlop()
{
    PrimaryComponentTick.bCanEverTick = true;
}

void UPaddockFlop::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UPaddockFlop, Pose);
    DOREPLIFETIME(UPaddockFlop, Puller);
    DOREPLIFETIME_CONDITION(UPaddockFlop, DownAt, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UPaddockFlop, DownYaw, COND_OwnerOnly);
}

AHorseRunner* UPaddockFlop::Holder() const { return Puller.Get(); }

void UPaddockFlop::RequestFlop()
{
    ServerToggleFlop(Pose.Recovery, IsDown());
}

void UPaddockFlop::RequestOffer()
{
    ServerPose(IsOffered() || Holder() ? EPaddockPosture::Limp : EPaddockPosture::Tail, Pose.Recovery);
}

void UPaddockFlop::RequestLaunch()
{
    ServerPose(IsLaunchReady() ? EPaddockPosture::Limp : EPaddockPosture::Braced, Pose.Recovery);
}

void UPaddockFlop::OnRep_Posture()
{
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    auto* Move = Horse.GetCharacterMovement();
    if (IsDown())
    {
        Horse.StopJumping();
        Move->DisableMovement();
    }
    else if (Move->MovementMode == MOVE_None)
        Move->SetMovementMode(MOVE_Falling);
}

void UPaddockFlop::ServerToggleFlop_Implementation(uint32 Recovery, bool bClientSawDown)
{
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    if (Recovery != Pose.Recovery)
    {
        // Keep the old recovery guarantee across a reset without letting a queued
        // pre-reset collapse change the rider's new posture.
        if (bClientSawDown && IsDown())
            Stand(Horse);
        return;
    }
    // Reliable taps arrive in order; resolve each against the server's current
    // state, even when the owner has not received the preceding posture yet.
    ServerPose_Implementation(IsDown() ? EPaddockPosture::Standing : EPaddockPosture::Limp, Recovery);
}

void UPaddockFlop::ServerPose_Implementation(EPaddockPosture Wanted, uint32 Recovery)
{
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    if (Wanted == EPaddockPosture::Standing)
    {
        if (IsDown())
            Stand(Horse);
        return;
    }
    if (Recovery != Pose.Recovery ||
        (Wanted != EPaddockPosture::Limp && Wanted != EPaddockPosture::Tail && Wanted != EPaddockPosture::Braced))
        return;
    const double Now = GetWorld()->GetTimeSeconds();
    if (Wanted == EPaddockPosture::Limp && IsDown())
    {
        BreakContact();
        return;
    }
    if (Now < NextPose || (Wanted != EPaddockPosture::Limp && Now < ProtectedUntil))
        return;
    if (!IsDown())
    {
        Paddock::Release(Horse);
        SlideVelocity = Horse.GetVelocity().GetClampedToMaxSize(1250.);
        DownAt = Horse.GetActorLocation();
        DownYaw = Horse.GetActorRotation().Yaw;
        Loose = 1;
        ++Pose.Flops;
    }
    if (Holder())
    {
        BreakContact();
        return;
    }
    NextPose = Now + .2;
    Pose.Posture = Wanted;
    OnRep_Posture();
    Horse.ForceNetUpdate();
}

bool UPaddockFlop::TryTow(AHorseRunner* Rider)
{
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    if (!Horse.HasAuthority() || !IsValid(Rider) || Rider == &Horse ||
        !PaddockFlopMotion::CanTow(Pose.Posture, Paddock::Down(*Rider), Horse.GetDistanceTo(Rider),
                                   ProtectedUntil - GetWorld()->GetTimeSeconds()))
        return false;
    Puller = Rider;
    Pose.Posture = EPaddockPosture::Towed;
    Horse.ForceNetUpdate();
    return true;
}

bool UPaddockFlop::TryLaunch(AHorseRunner* Kicker, FVector Direction)
{
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    if (!Horse.HasAuthority() || !IsLaunchReady() || !IsValid(Kicker) || Kicker == &Horse ||
        Paddock::Down(*Kicker) || Horse.GetDistanceTo(Kicker) > 500 || Direction.ContainsNaN())
        return false;
    const FVector Aim = Direction.GetSafeNormal2D();
    if (Aim.IsZero())
        return false;
    BreakContact();
    SlideVelocity = Aim * 740 + FVector(0, 0, 570);
    return true;
}

bool UPaddockFlop::TryNudge(AHorseRunner* Kicker, FVector Direction)
{
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    auto* Move = Horse.GetCharacterMovement();
    const double Now = GetWorld()->GetTimeSeconds();
    // A nudge never overrides a rider's chosen body state or interferes with
    // recovery. A target-wide cooldown also bounds a group of simultaneous kicks.
    if (!Horse.HasAuthority() || IsDown() || !Move->IsActive() || !Move->HasValidData() || !Move->IsMovingOnGround() || !IsValid(Kicker) ||
        Kicker == &Horse || Paddock::Down(*Kicker) || Horse.GetDistanceTo(Kicker) > 500 ||
        Direction.ContainsNaN() || Now < ProtectedUntil || Now < NudgeProtectedUntil)
        return false;
    const FVector Aim = Direction.GetSafeNormal2D();
    if (Aim.IsZero())
        return false;
    Move->AddImpulse(Aim * 280., true);
    NudgeProtectedUntil = Now + 2.;
    return true;
}

void UPaddockFlop::BreakContact()
{
    if (!GetOwner()->HasAuthority() || !IsDown() || Pose.Posture == EPaddockPosture::Limp)
        return;
    Puller = nullptr;
    ProtectedUntil = GetWorld()->GetTimeSeconds() + .8;
    Pose.Posture = EPaddockPosture::Limp;
    GetOwner()->ForceNetUpdate();
}

void UPaddockFlop::Rescue()
{
    ResetBody(true);
}

void UPaddockFlop::ResetBody(bool bInvalidatePending)
{
    if (!GetOwner()->HasAuthority())
        return;
    if (bInvalidatePending)
        ++Pose.Recovery;
    BreakContact();
    // A rescue/reset must not carry a queued nudge into the new position.
    CastChecked<AHorseRunner>(GetOwner())->GetCharacterMovement()->ClearAccumulatedForces();
    NudgeProtectedUntil = GetWorld()->GetTimeSeconds() + .8;
    SlideVelocity = FVector::ZeroVector;
    NextPose = 0;
    Pose.Posture = EPaddockPosture::Standing;
    OnRep_Posture();
    GetOwner()->ForceNetUpdate();
}

void UPaddockFlop::Stand(AHorseRunner& Horse)
{
    const auto* Capsule = Horse.GetCapsuleComponent();
    FCollisionQueryParams Query(SCENE_QUERY_STAT(PaddockRise), true, &Horse);
    const FVector Here = Horse.GetActorLocation();
    const FQuat Facing = Horse.GetActorQuat();
    bool bFound = false;
    // First try the current footprint. Search short rings for a floor, testing the upright
    // chest too, so getting up under the edge of a tilted plank cannot pin a rider.
    for (int32 I = 0; I <= 24; ++I)
    {
        const double Radius = I == 0 ? 0. : I <= 8 ? 130. : 280.;
        const double Yaw = I <= 8 ? 45. * I : 22.5 * I;
        const FVector Test = Here + FRotator(0, Yaw, 0).Vector() * Radius;
        FHitResult Floor;
        if (!GetWorld()->LineTraceSingleByChannel(Floor, Test + FVector(0, 0, 40), Test - FVector(0, 0, 450), ECC_Pawn, Query)
            || Floor.ImpactNormal.Z < .74 || !Floor.GetComponent() || Floor.GetComponent()->IsSimulatingPhysics())
            continue;
        const FVector At = Floor.ImpactPoint + FVector(0, 0, Capsule->GetScaledCapsuleHalfHeight() + 4.);
        if (GetWorld()->OverlapBlockingTestByChannel(At, Facing, ECC_Pawn, Capsule->GetCollisionShape(), Query) ||
            GetWorld()->OverlapBlockingTestByChannel(At + FVector(0, 0, 46), Facing, ECC_Pawn,
                                                      FCollisionShape::MakeBox(FVector(horse::headOnReach(), horse::kBody[0].ey, horse::kBody[0].ez)), Query))
            continue;
        Horse.SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
        bFound = true;
        break;
    }
    // A regular toggle is not an external rescue. Keep subsequent rapid taps valid.
    ResetBody(false);
    if (!bFound && UPaddockFieldFeature::Rescue(Horse))
    {
        // A fallback relocates the rider, so queued pre-relocation input is stale.
        ++Pose.Recovery;
        Horse.ForceNetUpdate();
    }
    ClientRecovered(Horse.GetActorLocation(), Horse.GetActorRotation().Yaw, Pose.Flops);
}

void UPaddockFlop::ClientRecovered_Implementation(FVector_NetQuantize10 At, float Yaw, uint8 Flops)
{
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
#if WITH_DEV_AUTOMATION_TESTS
    if (auto* Probe = Horse.FindComponentByClass<UPaddockFlopRecoveryOrderProbe>(); Probe && Probe->CaptureRecovery(At, Yaw, Flops))
        return;
#endif
    if (paddockflop::standIsStale(Pose.Flops, Flops))
        return;
    Horse.SetActorLocationAndRotation(At, FRotator(0, Yaw, 0), false, nullptr, ETeleportType::TeleportPhysics);
}

void UPaddockFlop::Slide(AHorseRunner& Horse, float Delta)
{
    FVector Muzzle = FVector::ZeroVector;
    if (Pose.Posture == EPaddockPosture::Towed)
    {
        if (!IsValid(Puller.Get()) || !Puller->GetController() || Paddock::Down(*Puller) || Horse.GetDistanceTo(Puller) > 610)
            BreakContact();
        else
            Muzzle = Paddock::Mouth(Puller->GetActorLocation(), Puller->GetActorForwardVector());
    }

    FCollisionQueryParams Query(SCENE_QUERY_STAT(PaddockFloor), true, &Horse);
    const FCollisionShape Capsule = Horse.GetCapsuleComponent()->GetCollisionShape();
    const FVector TailOffset = Horse.GetActorForwardVector() * -132.;
    const double Interval = FMath::Min(Delta, .1f);
    const int32 Steps = FMath::Max(1, FMath::CeilToInt(Interval * 90.));
    const double Dt = Interval / Steps;
    for (int32 Step = 0; Step < Steps; ++Step)
    {
        const FVector Here = Horse.GetActorLocation();
        FHitResult Ground;
        const bool bFloor = GetWorld()->SweepSingleByChannel(Ground, Here, Here - FVector(0, 0, 6),
                                                             FQuat::Identity, ECC_Pawn, Capsule, Query)
                         && Ground.ImpactNormal.Z > .55;
        const FVector Pull = Puller ? Muzzle - Here - TailOffset : FVector::ZeroVector;
        SlideVelocity = PaddockFlopMotion::Advance(SlideVelocity, bFloor ? FVector(Ground.ImpactNormal) : FVector::ZeroVector,
                                                    Pull, GetWorld()->GetGravityZ(), Dt);
        if (SlideVelocity.IsNearlyZero())
            break;
        FHitResult Hit;
        Horse.AddActorWorldOffset(SlideVelocity * Dt, true, &Hit);
        if (Hit.IsValidBlockingHit())
        {
            const FVector Tangent = FVector::VectorPlaneProject(SlideVelocity, Hit.Normal);
            SlideVelocity = Tangent;
            Horse.AddActorWorldOffset(Tangent * (Dt * (1. - Hit.Time)), true);
        }
    }
    DownAt = Horse.GetActorLocation();
}

void UPaddockFlop::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    if (Horse.IsLocallyControlled() && Paddock::InputActive(Horse))
    {
        if (auto* PC = Cast<APlayerController>(Horse.GetController()); PC && !Paddock::InterruptPressed(*PC))
        {
            using PaddockControls::EAction;
            const auto& Keys = PaddockControls::Current();
            const bool Modifier = PC->IsInputKeyDown(EKeys::Gamepad_Special_Left);
            if (PC->WasInputKeyJustPressed(Keys.Get(EAction::Flop)) || ((!Modifier || !Horse.FindComponentByClass<UConsentingPassengersComponent>()) && PC->WasInputKeyJustPressed(EKeys::Gamepad_RightShoulder)))
                RequestFlop();
            else if (PC->WasInputKeyJustPressed(Keys.Get(EAction::Tail)) || (!Modifier && PC->WasInputKeyJustPressed(EKeys::Gamepad_DPad_Left)))
                RequestOffer();
            else if (PC->WasInputKeyJustPressed(Keys.Get(EAction::Brace)) || (!Modifier && PC->WasInputKeyJustPressed(EKeys::Gamepad_DPad_Right)))
                RequestLaunch();
        }
    }
    if (IsDown())
    {
        if (Horse.HasAuthority())
            Slide(Horse, Delta);
        else if (Horse.IsLocallyControlled())
        {
            const FVector From = Horse.GetActorLocation();
            const FVector At = FVector::DistSquared(From, DownAt) > 400. * 400. ? FVector(DownAt)
                : FMath::VInterpTo(From, DownAt, Delta, 26.f);
            Horse.SetActorLocationAndRotation(At, FRotator(0, DownYaw, 0));
        }
    }
    if (GetNetMode() != NM_DedicatedServer && (IsDown() || Roll > 0))
        Animate(Horse, Delta);
}

void UPaddockFlop::Animate(AHorseRunner& Horse, float Delta)
{
    if (!Visual.IsValid())
    {
        Visual = Horse.FindComponentByClass<UNaqeebMesh>();
        if (!Visual.IsValid())
            return;
        Visual->AddTickPrerequisiteComponent(this);
    }
    using namespace lowpoly;
    static const FName Layer(TEXT("PaddockFlop"));
    if (IsDown() && Roll == 0)
        Loose = 1.f;
    Roll = FMath::FInterpConstantTo(Roll, IsDown() ? 1.f : 0.f, Delta, IsDown() ? 2.85f : 2.4f);
    if (Roll <= 0)
    {
        Visual->SetTurns(Layer, {});
        Brace = Tail = 0;
        return;
    }
    Tail = FMath::FInterpConstantTo(Tail, IsOffered() || Holder() ? 1.f : 0.f, Delta, 4.f);
    Brace = FMath::FInterpConstantTo(Brace, IsLaunchReady() ? 1.f : 0.f, Delta, 5.f);
    Loose = FMath::Max(0.f, Loose - Delta * .85f);
    const double Time = GetWorld()->GetTimeSeconds();
    const double Weight = FMath::SmoothStep(0.f, 1.f, Roll);
    const double Wobble = Loose * std::sin((1 - Loose) * 15.);
    const double Rock = 1.6 * std::sin(Time * 2.3);
    const Quat Side = about({1, 0, 0}, Weight * (90 + Rock + Wobble * 6 + 18 * Brace));
    std::vector<BoneTurn> Turns;
    Turns.reserve(24);
    auto Add = [&](FName Name, Quat Q, Vec Offset = Vec{})
    {
        const int32 Joint = Visual->GetBoneIndex(Name);
        if (Joint != INDEX_NONE)
            Turns.push_back({Joint, Q, Offset, Weight});
    };

    // Rotate just the skeleton around its pelvis. Keep the legs clear through the arc,
    // settle onto the barrel and let the joints trail the shoulder on impact.
    const double Drop = 80. * Weight * Weight;
    Add(TEXT("Pelvis"), Side, {0, -26. * Weight, -Drop});
    auto Bend = [&](FName Name, double Angle)
    {
        Add(Name, Side * about({0, 1, 0}, Weight * Angle) * Side.inverse());
    };
    Bend(TEXT("Neck"), -10 + Rock + 15 * Brace);
    Bend(TEXT("Head"), 9 - 8 * Brace);
    Bend(TEXT("Tail1"), -64 * Tail - Wobble * 10);
    Bend(TEXT("Tail2"), -23 * Tail);
    Bend(TEXT("Tail3"), Tail * (12 + 12 * std::sin(Time * 6)));
    for (int32 I = 0; I < 2; ++I)
    {
        const double Flutter = (I ? 1 : -1) * (5 * Wobble + 2 * std::sin(Time * 3));
        const double Gather = 1 + .9 * Brace;
        Bend(I ? TEXT("UpperArm_R") : TEXT("UpperArm_L"), 14 * Gather + Flutter);
        Bend(I ? TEXT("Forearm_R") : TEXT("Forearm_L"), 13 * Gather - Flutter);
        Bend(I ? TEXT("Cannon_F_R") : TEXT("Cannon_F_L"), -36 * Gather + Flutter);
        Bend(I ? TEXT("Thigh_R") : TEXT("Thigh_L"), 18 * Gather - Flutter);
        Bend(I ? TEXT("Gaskin_R") : TEXT("Gaskin_L"), -30 * Gather + Flutter);
        Bend(I ? TEXT("Cannon_H_R") : TEXT("Cannon_H_L"), 19 * Gather - Flutter);
    }
    Visual->SetTurns(Layer, Turns);
}
