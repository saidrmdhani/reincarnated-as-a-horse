#pragma once
#include "Foundation/PastureProbe.h"
#include "ConsentingPassengersProbe.generated.h"

// Exercises the public player actions and observes the replicated result on both clients.
UCLASS()
class UConsentingPassengersProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Props) const override;
protected:
    void Drive(AHorseRunner& Self, float DeltaTime) override;
private:
    UPROPERTY(Replicated) uint8 Role = 255;
    UPROPERTY(Replicated) float Start = 0;
    bool bRequestedReady = false, bServerReady = false;
    uint8 Phase = 0;
    UFUNCTION(Server, Reliable) void Ready();
};

UCLASS()
class UConsentingPassengersProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UConsentingPassengersProbeFeature() { ProbeClass = UConsentingPassengersProbe::StaticClass(); }
};
