#include "Features/SpinJump/SpinJumpProbe.h"
#include "Features/RideNaqeeb/RideNaqeeb.h"
#include "Features/SpinJump/SpinJump.h"
#include "Components/CapsuleComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Pasture.h"

namespace
{
// Taps of Space through the rider's own key path: a double tap, then a second tap too late.
struct FTap
{
    float At;
    bool bJump;
};
constexpr FTap Taps[] = {{1.5f, true}, {1.65f, false}, {4.5f, true}, {4.95f, false}};
constexpr float GroundRequestAt = 6;
constexpr float HoldJump = .1f;

// How far the posed head is turned from its rest rotation relative to the poll.
float HeadTurn(UNaqeebMesh& Mesh)
{
    const USkeletalMesh* Model = Mesh.GetSkeletalMeshAsset();
    if (!Model)
        return 0;
    const FReferenceSkeleton& Skeleton = Model->GetRefSkeleton();
    const int32 Head = Skeleton.FindBoneIndex(TEXT("Head"));
    const TArray<FTransform>& Posed = Mesh.GetBoneSpaceTransforms();
    if (!Posed.IsValidIndex(Head))
        return 0;
    const FQuat Rest = Skeleton.GetRefBonePose()[Head].GetRotation();
    return FMath::RadiansToDegrees(Posed[Head].GetRotation().AngularDistance(Rest));
}

FString Describe(const TArray<FSpinJumpSighting>& Jumps)
{
    FString Text;
    for (const FSpinJumpSighting& Jump : Jumps)
        Text += FString::Printf(TEXT(" [rise %.0f cm, spin %.0f, head %.0f]"), Jump.Rise, Jump.Spin, Jump.Turn);
    return Text;
}
} // namespace

void USpinJumpProbe::Track(const AHorseRunner& Horse, float Spin, float Turn, float DeltaTime)
{
    const bool bFalling = Horse.GetCharacterMovement()->IsFalling();
    const float Z = Horse.GetActorLocation().Z;
    if (!bFalling && !bInJump)
    {
        GroundZ = Z;
        bHaveGround = true;
        return;
    }
    // A delayed peer can first arrive above takeoff. Upward velocity distinguishes
    // a jump from a spawn drop without requiring a sample within the first 30 cm.
    if (!bInJump && Horse.GetVelocity().Z > 100)
    {
        if (!bHaveGround)
        {
            FHitResult Floor;
            FCollisionQueryParams Query(SCENE_QUERY_STAT(SpinProbeFloor), false, &Horse);
            const FVector Start = Horse.GetActorLocation();
            if (!Horse.GetWorld()->LineTraceSingleByChannel(Floor, Start, Start - FVector(0, 0, 10000), ECC_Pawn, Query))
                return;
            GroundZ = Floor.ImpactPoint.Z + Horse.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
            bHaveGround = true;
        }
        Jumps.AddDefaulted();
        bInJump = true;
        GroundedFor = 0;
    }
    if (bInJump)
    {
        FSpinJumpSighting& Jump = Jumps.Last();
        Jump.Rise = FMath::Max(Jump.Rise, Z - GroundZ);
        Jump.Spin = FMath::Max(Jump.Spin, Spin);
        Jump.Turn = FMath::Max(Jump.Turn, Turn);
        // A proxy can briefly report walking during correction or packet loss.
        // Keep the same sighting until the landing persists, while continuing to
        // measure its actual height and posed head throughout that interval.
        GroundedFor = bFalling ? 0.f : GroundedFor + DeltaTime;
        if (GroundedFor >= .2f)
        {
            bInJump = false;
            GroundZ = Z;
            bHaveGround = true;
        }
    }
}

void USpinJumpProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    auto* Spin = Self.FindComponentByClass<USpinJump>();
    if (!Spin)
    {
        if (Elapsed > 3)
            Fail(TEXT("the rider has no SpinJump component"));
        return;
    }
    // Time the taps from this rider's first drive; Elapsed also counts time before possession.
    if (Step == 0)
    {
        Self.RequestGait(EHorseGait::Gallop);
        ++Step;
    }
    else
        Clock += DeltaTime;
    if (Clock < GroundRequestAt + .5f)
        Self.AddMovementInput(FVector::ForwardVector);

    bool bHold = false;
    for (const FTap& Tap : Taps)
        bHold |= Tap.bJump && Clock >= Tap.At && Clock < Tap.At + HoldJump;
    if (bHold)
        Self.Jump();
    else
        Self.StopJumping();
    const int32 TapCount = UE_ARRAY_COUNT(Taps);
    while (Step <= TapCount && Clock >= Taps[Step - 1].At)
    {
        if (Taps[Step - 1].bJump)
            Self.Jump();
        Spin->PressSpace();
        if (Step == TapCount)
            LateReason = Spin->LastRefusal;
        ++Step;
    }
    if (Step == TapCount + 1 && Clock >= GroundRequestAt)
    {
        Spin->ServerHighJump();
        ++Step;
    }
    Track(Self, Spin->HeadAngle(), 0, DeltaTime);

    if (Step > TapCount + 1 && Spin->bServerRefused && Jumps.Num() >= 2 && !bInJump)
    {
        const FSpinJumpSighting& High = Jumps[0];
        const FSpinJumpSighting& Late = Jumps[1];
        if (Jumps.Num() == 2 && High.Rise >= 180 && High.Rise <= 230 && High.Spin > 300 && Late.Rise <= 110 &&
            Late.Spin == 0 && LateReason == TEXT("second tap too late") && Spin->LastRefusal == TEXT("direct boost is unavailable"))
            Pass(TEXT("double tap rose about 2 m with a spin, a late tap jumped normally and the server refused a boost on the ground"));
        else
            Fail(FString::Printf(TEXT("jumps%s, late tap '%s', server '%s'"), *Describe(Jumps), *LateReason, *Spin->LastRefusal));
    }
    else if (Clock > 10)
        Fail(FString::Printf(TEXT("incomplete: jumps%s, late tap '%s', server '%s'"), *Describe(Jumps), *LateReason, *Spin->LastRefusal));
}

void USpinJumpProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    auto* Spin = Peer.FindComponentByClass<USpinJump>();
    auto* Mesh = Peer.FindComponentByClass<UNaqeebMesh>();
    if (!Spin || !Mesh)
    {
        if (Elapsed > 3)
            Fail(TEXT("the peer has no SpinJump component or Naqeeb mesh"));
        return;
    }
    // Headless clients normally skip bone refresh when nothing is rendered.
    Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    Track(Peer, Spin->HeadAngle(), HeadTurn(*Mesh), DeltaTime);

    if (Jumps.Num() >= 2 && !bInJump)
    {
        const FSpinJumpSighting& High = Jumps[0];
        const FSpinJumpSighting& Late = Jumps[1];
        if (High.Rise >= 180 && High.Spin > 300 && High.Turn > 90 && Late.Rise <= 110 && Late.Spin == 0)
            Pass(TEXT("saw the peer's high jump with its head turned, then an ordinary jump"));
        else
            Fail(FString::Printf(TEXT("peer jumps%s"), *Describe(Jumps)));
    }
    else if (Elapsed > 10)
        Fail(FString::Printf(TEXT("incomplete: peer jumps%s"), *Describe(Jumps)));
}
