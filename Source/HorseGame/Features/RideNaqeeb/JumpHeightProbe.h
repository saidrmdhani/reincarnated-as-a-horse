#pragma once

#include "Foundation/PastureProbe.h"
#include "JumpHeightProbe.generated.h"

UCLASS()
class UJumpHeightProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;

protected:
    virtual void Drive(AHorseRunner& Self, float Delta) override;

private:
    UPROPERTY(Replicated) float ServerTap = 0;
    UPROPERTY(Replicated) float ServerHold = 0;
    float ServerGround = 0, ServerTop = 0, Ground = 0, Top = 0, StageTime = 0, Tap = 0;
    int32 ServerJumps = 0, Stage = 0;
    bool bServerGrounded = false, bServerAirborne = false, bReleased = false;
};

UCLASS()
class UJumpHeightProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UJumpHeightProbeFeature() { ProbeClass = UJumpHeightProbe::StaticClass(); }
};
