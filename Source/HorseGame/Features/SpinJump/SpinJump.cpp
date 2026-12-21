#include "Features/SpinJump/SpinJump.h"
#include "Features/RideNaqeeb/RideNaqeeb.h"
#include "Engine/World.h"
#include "Foundation/RidingMovement.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

USpinJumpFeature::USpinJumpFeature()
{
    bEnabledByDefault = true;
}

void USpinJumpFeature::HorseReady(AHorseRunner& Horse)
{
    AddReplicatedComponent<USpinJump>(Horse);
}

USpinJump::USpinJump()
{
    PrimaryComponentTick.bCanEverTick = true;
}

void USpinJump::BeginPlay()
{
    Super::BeginPlay();
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    // Sample the first tap before movement changes the horse to falling.
    Horse->GetCharacterMovement()->AddTickPrerequisiteComponent(this);
    TakeoffZ = Horse->GetActorLocation().Z;
    Horse->MovementModeChangedDelegate.AddDynamic(this, &USpinJump::MovementChanged);
    Horse->CoyoteJumped.AddUObject(this, &USpinJump::CoyoteTakeoff);
    Horse->JumpInputPressed.AddUObject(this, &USpinJump::QueueTap);
    auto* Move = CastChecked<URidingMovement>(Horse->GetCharacterMovement());
    Move->ServerSpinMove.AddUObject(this, &USpinJump::ServerMoveBoost);
    Move->ReplaySpinMove.AddUObject(this, &USpinJump::ReplayMoveBoost);
    Move->BeforeControlledMove.AddUObject(this, &USpinJump::ProcessPendingTap);
    Move->CaptureSpinPrediction.BindUObject(this, &USpinJump::SavePrediction);
    Move->RestoreSpinPrediction.BindUObject(this, &USpinJump::RestorePrediction);
}

void USpinJump::SavePrediction(FRidingSpinPrediction& State) const
{
    State.PressTime = PressTime;
    State.TakeoffTime = TakeoffTime;
    State.TakeoffZ = TakeoffZ;
    State.bBoosted = bBoosted;
    State.bJumpTakeoff = bJumpTakeoff;
    State.bValid = true;
}

void USpinJump::RestorePrediction(const FRidingSpinPrediction& State)
{
    PressTime = State.PressTime;
    TakeoffTime = State.TakeoffTime;
    TakeoffZ = State.TakeoffZ;
    bBoosted = State.bBoosted;
    bJumpTakeoff = State.bJumpTakeoff;
}

void USpinJump::ProcessPendingTap()
{
    if (bTapPending)
    {
        bTapPending = false;
        PressSpace();
    }
}

void USpinJump::QueueTap()
{
    bTapPending = true;
}

double USpinJump::TakeoffClock() const
{
    const auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    const auto* Move = CastChecked<URidingMovement>(Horse->GetCharacterMovement());
    if (Horse->HasAuthority() && !Horse->IsLocallyControlled() && Move->HasPredictionData_Server())
        return Move->GetPredictionData_Server_Character()->ServerAccumulatedClientTimeStamp;
    return GetWorld()->GetTimeSeconds();
}

void USpinJump::CoyoteTakeoff()
{
    if (CastChecked<AHorseRunner>(GetOwner())->bClientUpdating)
        return;
    TakeoffTime = PressTime = GetWorld()->GetTimeSeconds();
    TakeoffMoveTime = TakeoffClock();
    TakeoffZ = GetOwner()->GetActorLocation().Z;
    bBoosted = false;
    bJumpTakeoff = true;
}

void USpinJump::MovementChanged(ACharacter* Character, EMovementMode PrevMovementMode, uint8 PreviousCustomMode)
{
    if (Character->bClientUpdating)
        return;
    if (!Character->GetCharacterMovement()->IsFalling())
    {
        bBoosted = false;
        bJumpTakeoff = false;
    }
    else if (PrevMovementMode != MOVE_Falling)
    {
        // The jump's velocity is set but the capsule has not moved yet.
        TakeoffTime = GetWorld()->GetTimeSeconds();
        TakeoffMoveTime = TakeoffClock();
        TakeoffZ = Character->GetActorLocation().Z;
        // A buffered press was sampled in the previous jump. Arm the second
        // tap on actual takeoff, including when there was no grounded key poll.
        PressTime = Character->GetVelocity().Z > 0 ? TakeoffTime : -1;
        bJumpTakeoff = Character->GetVelocity().Z > 0;
    }
}

void USpinJump::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    // The rider already started its own spin.
    DOREPLIFETIME_CONDITION(USpinJump, Spins, COND_SkipOwner);
}

const TCHAR* USpinJump::Refusal(bool bFalling, bool bAlreadyBoosted, float Age, float Window, float ZVelocity, float Speed)
{
    if (!bFalling)
        return TEXT("not in the air");
    if (bAlreadyBoosted)
        return TEXT("already boosted this jump");
    if (!FMath::IsFinite(Age) || Age < 0)
        return TEXT("invalid takeoff time");
    if (Age > Window)
        return TEXT("second tap too late");
    if (ZVelocity <= 0)
        return TEXT("already past the top of the jump");
    if (Speed < MinSpeed)
        return TEXT("standing still");
    return nullptr;
}

float USpinJump::BoostSpeed(float Rise, float Gravity)
{
    return FMath::Sqrt(2 * FMath::Max(1.f, Gravity) * FMath::Max(0.f, ApexHeight - Rise));
}

float USpinJump::SpinAngle(float Fraction)
{
    return 360 * FMath::SmoothStep(0.f, 1.f, Fraction);
}

void USpinJump::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    // The horse samples each edge once. Drop it if controls become unavailable
    // before the movement component can process it.
    if (Horse->IsLocallyControlled())
        if (!FRidingInput::Active(Cast<APlayerController>(Horse->GetController())) || Horse->GetCharacterMovement()->MovementMode == MOVE_None)
            bTapPending = false;

    if (GetNetMode() == NM_DedicatedServer)
        return;
    // Finish the turn quickly after landing.
    if (Progress < 1)
        Progress = FMath::Min(1.f, Progress + Delta / SpinSeconds * (Horse->GetCharacterMovement()->IsFalling() ? 1 : 4));
    if (!Naqeeb)
    {
        // RideNaqeeb registers its mesh when the horse is ready; without it there is no head.
        Naqeeb = Horse->FindComponentByClass<UNaqeebMesh>();
        if (Naqeeb)
            Naqeeb->AddTickPrerequisiteComponent(this);
    }
    if (Naqeeb)
        Naqeeb->HeadSpin = HeadAngle();
}

void USpinJump::PressSpace()
{
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    const float Now = GetWorld()->GetTimeSeconds();
    if (!Horse->GetCharacterMovement()->IsFalling())
        return;
    const FVector Velocity = Horse->GetVelocity();
    const float Age = PressTime < 0 ? UE_MAX_FLT : Now - PressTime;
    if (const TCHAR* Reason = Refusal(true, bBoosted, Age, DoubleTapSeconds, Velocity.Z, Velocity.Size2D()))
    {
        LastRefusal = Reason;
        UE_LOG(LogTemp, Log, TEXT("SpinJump %s ordinary jump: %s"), *Horse->GetName(), Reason);
        return;
    }
    PressTime = -1;
    bServerRefused = false;
    if (!Horse->HasAuthority())
    {
        LocalRequest = CastChecked<URidingMovement>(Horse->GetCharacterMovement())->QueueSpinMove();
        if (RevokedRequest == LocalRequest)
            RevokedRequest = 0;
    }
    Boost(*Horse);
}

void USpinJump::ServerHighJump_Implementation()
{
    // Boosts use the validated movement stream, never an unordered request.
    ClientRefused(TEXT("direct boost is unavailable"), 0);
}

void USpinJump::ServerMoveBoost(uint8 RequestId)
{
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    if (!Horse->HasAuthority() || RequestId == LastServerRequest)
        return;
    LastServerRequest = RequestId;
    const FVector Velocity = Horse->GetVelocity();
    const float Age = TakeoffClock() - TakeoffMoveTime;
    if (const TCHAR* Reason = Refusal(Horse->GetCharacterMovement()->IsFalling() && bJumpTakeoff, bBoosted, Age,
                                      DoubleTapSeconds + ServerSlackSeconds, Velocity.Z, Velocity.Size2D()))
    {
        UE_LOG(LogTemp, Display, TEXT("SpinJump refused %s: %s"), *Horse->GetName(), Reason);
        ClientRefused(Reason, RequestId);
        return;
    }
    Boost(*Horse);
}

void USpinJump::ReplayMoveBoost(uint8 RequestId)
{
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    if (!RequestId || RequestId == RevokedRequest || !Horse->GetCharacterMovement()->IsFalling())
        return;
    const float Rise = Horse->GetActorLocation().Z - TakeoffZ;
    Horse->LaunchCharacter(FVector(0, 0, BoostSpeed(Rise, -Horse->GetCharacterMovement()->GetGravityZ())), false, true);
    bBoosted = true;
}

void USpinJump::Boost(AHorseRunner& Horse)
{
    // Rider and server both launch, so the rider sees the boost at once and the server's
    // movement agrees with it.
    const float Rise = Horse.GetActorLocation().Z - TakeoffZ;
    Horse.LaunchCharacter(FVector(0, 0, BoostSpeed(Rise, -Horse.GetCharacterMovement()->GetGravityZ())), false, true);
    bBoosted = true;
    Progress = 0;
    if (Horse.HasAuthority())
    {
        ++Spins;
        Horse.ForceNetUpdate();
    }
    UE_LOG(LogTemp, Display, TEXT("SpinJump %s high jump from %.0f cm"), *Horse.GetName(), Rise);
}

void USpinJump::ClientRefused_Implementation(const FString& Reason, uint8 RequestId)
{
    if (RequestId && RequestId != LocalRequest)
        return;
    if (RequestId)
        RevokedRequest = RequestId;
    // The server's movement correction undoes the predicted height.
    LastRefusal = Reason;
    bServerRefused = true;
    Progress = 1;
    UE_LOG(LogTemp, Display, TEXT("SpinJump server refused the high jump: %s"), *Reason);
}

void USpinJump::OnRep_Spins()
{
    // A horse that reaches a late joiner keeps still; only spins seen during play animate.
    if (HasBegunPlay())
        Progress = 0;
}
