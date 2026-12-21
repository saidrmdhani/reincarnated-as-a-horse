#include "Features/SpinJump/SpinJump.h"
#include "Features/RideNaqeeb/RideNaqeeb.h"
#include "Engine/World.h"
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
}

void USpinJump::CoyoteTakeoff()
{
    TakeoffTime = PressTime = GetWorld()->GetTimeSeconds();
    TakeoffZ = GetOwner()->GetActorLocation().Z;
    bBoosted = false;
    bJumpTakeoff = true;
}

void USpinJump::MovementChanged(ACharacter* Character, EMovementMode PrevMovementMode, uint8 PreviousCustomMode)
{
    if (!Character->GetCharacterMovement()->IsFalling())
    {
        bBoosted = false;
        bJumpTakeoff = false;
    }
    else if (PrevMovementMode != MOVE_Falling)
    {
        // The jump's velocity is set but the capsule has not moved yet.
        TakeoffTime = GetWorld()->GetTimeSeconds();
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

float USpinJump::ServerValidationVelocity(float ZVelocity, float Gravity)
{
    // A reliable boost request can arrive after the ordinary jump's apex.
    // Allow the same bounded latency already used for the server time window.
    return ZVelocity + FMath::Max(0.f, Gravity) * ServerSlackSeconds;
}

float USpinJump::SpinAngle(float Fraction)
{
    return 360 * FMath::SmoothStep(0.f, 1.f, Fraction);
}

void USpinJump::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    // Read Space exactly where the foundation does, so every jump tap is seen.
    if (Horse->IsLocallyControlled())
        if (auto* PC = Cast<APlayerController>(Horse->GetController()); PC && PC->WasInputKeyJustPressed(EKeys::SpaceBar))
            PressSpace();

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
    Boost(*Horse);
    if (!Horse->HasAuthority())
        ServerHighJump();
}

void USpinJump::ServerHighJump_Implementation()
{
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    const FVector Velocity = Horse->GetVelocity();
    const float Age = GetWorld()->GetTimeSeconds() - TakeoffTime;
    const float ValidationZ = ServerValidationVelocity(Velocity.Z, -Horse->GetCharacterMovement()->GetGravityZ());
    if (const TCHAR* Reason = Refusal(Horse->GetCharacterMovement()->IsFalling() && bJumpTakeoff, bBoosted, Age,
                                      DoubleTapSeconds + ServerSlackSeconds, ValidationZ, Velocity.Size2D()))
    {
        UE_LOG(LogTemp, Display, TEXT("SpinJump refused %s: %s"), *Horse->GetName(), Reason);
        ClientRefused(Reason);
        return;
    }
    Boost(*Horse);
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

void USpinJump::ClientRefused_Implementation(const FString& Reason)
{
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
