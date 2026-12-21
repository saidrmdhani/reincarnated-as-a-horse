#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Foundation/PastureFeature.h"
#include "Features/GameFeelFeedback/FeedbackPolicy.h"
#include "GameFeelFeedback.generated.h"

class ACharacter;
class APlayerController;

UCLASS()
class UGameFeelFeedbackFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    UGameFeelFeedbackFeature() { bEnabledByDefault = true; }
    virtual void HorseReady(AHorseRunner& Horse) override;
};

// Local-only: never replicates, changes movement, or plays another rider's cue.
UCLASS()
class UGameFeelFeedback : public UActorComponent
{
    GENERATED_BODY()
public:
    UGameFeelFeedback();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    void KickContact();

    uint32 PulseCount() const { return Pulses; }
    bool HasPulse() const { return Handle != 0; }

private:
    UFUNCTION()
    void MovementChanged(ACharacter* Character, EMovementMode Previous, uint8 PreviousCustomMode);
    void Pulse(float Intensity, float Duration);
    void Stop();

    GameFeelFeedback::FLanding Landing;
    TWeakObjectPtr<APlayerController> Output;
    uint64 Handle = 0;
    uint32 Pulses = 0;
    float Remaining = 0;
};
