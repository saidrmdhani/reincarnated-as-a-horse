#pragma once

#include "Foundation/PastureProbe.h"
#include "PaddockMouthToggleProbe.generated.h"

UCLASS()
class UPaddockMouthToggleProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
    virtual void Drive(AHorseRunner& Self, float Delta) override;

private:
    UFUNCTION(Server, Reliable)
    void ServerSample(uint8 Check);

    UPROPERTY(Replicated)
    uint8 Samples = 0;
    int32 Stage = 0;
    float Since = 0;
    bool bReleased = false, bSampled = false, bPeerHeld = false;
};

UCLASS()
class UPaddockMouthToggleProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UPaddockMouthToggleProbeFeature() { ProbeClass = UPaddockMouthToggleProbe::StaticClass(); }
    virtual void HorseReady(AHorseRunner& Horse) override;
};
