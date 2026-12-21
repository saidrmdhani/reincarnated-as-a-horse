#pragma once

#include "Foundation/PastureProbe.h"
#include "PaddockFlopRapidProbe.generated.h"

UCLASS()
class UPaddockFlopRapidProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
    virtual void Drive(AHorseRunner& Self, float Delta) override;

private:
    UFUNCTION(Server, Reliable)
    void ServerSample(uint8 Check, uint32 BeforeRescue);

    UPROPERTY(Replicated)
    uint8 Samples = 0;
    int32 Stage = 0;
    float Since = 0;
    bool bReleased = false, bSampled = false, bPeerDown = false;
    uint32 RescueRound = 0;
};

UCLASS()
class UPaddockFlopRapidProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UPaddockFlopRapidProbeFeature() { ProbeClass = UPaddockFlopRapidProbe::StaticClass(); }
};
