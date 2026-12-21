#include "Features/GameFeelFeedback/GameFeelFeedback.h"
#include "Foundation/RidingInput.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Pasture.h"

void UGameFeelFeedbackFeature::HorseReady(AHorseRunner& Horse)
{
    if (Horse.GetNetMode() != NM_DedicatedServer)
        NewObject<UGameFeelFeedback>(&Horse)->RegisterComponent();
}

UGameFeelFeedback::UGameFeelFeedback()
{
    PrimaryComponentTick.bCanEverTick = true;
}

void UGameFeelFeedback::BeginPlay()
{
    Super::BeginPlay();
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    Horse->MovementModeChangedDelegate.AddDynamic(this, &UGameFeelFeedback::MovementChanged);
    AddTickPrerequisiteComponent(Horse->GetCharacterMovement());
}

void UGameFeelFeedback::EndPlay(const EEndPlayReason::Type Reason)
{
    Stop();
    if (auto* Horse = Cast<AHorseRunner>(GetOwner()))
        Horse->MovementModeChangedDelegate.RemoveDynamic(this, &UGameFeelFeedback::MovementChanged);
    Super::EndPlay(Reason);
}

void UGameFeelFeedback::Stop()
{
    if (Handle && Output.IsValid())
        Output->PlayDynamicForceFeedback(0, 0, false, false, false, false, EDynamicForceFeedbackAction::Stop, Handle);
    Handle = 0;
    Remaining = 0;
    Output.Reset();
}

void UGameFeelFeedback::Pulse(float Intensity, float Duration)
{
    const auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    auto* Player = Cast<APlayerController>(Horse->GetController());
    const float Strength = GameFeelFeedback::Strength();
    if (!Horse->IsLocallyControlled() || !Horse->RidingInput.Gamepad || !FRidingInput::Active(Player) || Strength <= 0)
        return;
    if (Output.Get() != Player)
        Stop();
    Output = Player;
    Handle = Player->PlayDynamicForceFeedback(FMath::Clamp(Intensity * Strength, 0.f, 1.f), Duration,
        true, false, true, false, EDynamicForceFeedbackAction::Start, Handle);
    if (Handle)
    {
        Remaining = Duration;
        ++Pulses;
    }
}

void UGameFeelFeedback::KickContact()
{
    Pulse(.45f, .10f);
}

void UGameFeelFeedback::MovementChanged(ACharacter* Character, EMovementMode Previous, uint8 PreviousCustomMode)
{
    const auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    if (!Horse->IsLocallyControlled())
        return;
    const auto* Movement = Horse->GetCharacterMovement();
    if (Previous == MOVE_Falling && Movement->IsMovingOnGround())
    {
        const float Impact = Landing.Land(FPlatformTime::Seconds(), Character->bClientUpdating);
        if (Impact > 0)
            Pulse(.16f + .29f * Impact, .08f + .05f * Impact);
    }
    else if (Character->bClientUpdating)
        return;
    else if (Previous != MOVE_Falling && Movement->IsFalling())
        Landing.ResetAir();
    else if (!Movement->IsFalling())
        Landing.ResetAir();
}

void UGameFeelFeedback::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    auto* Player = Cast<APlayerController>(Horse->GetController());
    if (!Horse->IsLocallyControlled() || !Horse->RidingInput.Gamepad || !FRidingInput::Active(Player) || GameFeelFeedback::Strength() <= 0)
    {
        Stop();
        Landing.ResetAir();
        return;
    }
    if (Output.IsValid() && Output.Get() != Player)
        Stop();
    if (Handle && (Remaining -= FMath::Max(0.f, Delta)) <= 0)
        Stop();
    if (Horse->GetCharacterMovement()->IsFalling())
        Landing.Observe(Delta, Horse->GetVelocity().Z);
}
