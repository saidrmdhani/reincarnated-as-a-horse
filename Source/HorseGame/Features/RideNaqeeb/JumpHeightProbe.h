#pragma once

#include "Foundation/PastureProbe.h"
#include "JumpHeightProbe.generated.h"

UCLASS()
class UJumpHeightProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    virtual void BeginPlay() override;
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;

protected:
    virtual void Drive(AHorseRunner& Self, float Delta) override;

private:
    UFUNCTION()
    void MovementChanged(ACharacter* Character, EMovementMode Previous, uint8 PreviousCustom);
    void InputEdge();
    void InputConsumed(bool bBuffered, bool bCoyote);
    void AuthorityMove(float TimeStamp, uint8 Flags);
    FString DiagnosticState(AHorseRunner& Self) const;

    UPROPERTY(Replicated) float ServerTap = 0;
    UPROPERTY(Replicated) float ServerHold = 0;
    UPROPERTY(Replicated) int32 ServerJumps = 0;
    UPROPERTY(Replicated) int32 ServerTakeoffs = 0;
    UPROPERTY(Replicated) int32 ServerLandings = 0;
    float ServerGround = 0, ServerTop = 0, Ground = 0, Top = 0, StageTime = 0, Tap = 0;
    int32 Stage = 0, LocalEdges = 0, LocalConsumptions = 0, LocalTakeoffs = 0, LocalLandings = 0, LocalReplayTransitions = 0;
    bool bServerGrounded = false, bServerAirborne = false, bReleased = false, bServerFlight = false, bLocalFlight = false;
};

UCLASS()
class UJumpHeightProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UJumpHeightProbeFeature() { ProbeClass = UJumpHeightProbe::StaticClass(); }
};
