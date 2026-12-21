#pragma once
#include "Foundation/PastureProbe.h"
#include "BreakawayRopeProbe.generated.h"

// Two-client consent, release and field-reset check using the ordinary component actions.
UCLASS()
class UBreakawayRopeProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
protected:
    void Drive(AHorseRunner& Self, float Delta) override;
private:
    UFUNCTION(Server, Reliable) void Ready();
    UFUNCTION(Server, Reliable) void CheckRejection();
    UFUNCTION(Server, Reliable) void ResetField();
    UPROPERTY(Replicated) uint8 Role = 255;
    UPROPERTY(Replicated) double Start = 0;
    UPROPERTY(Replicated) bool bRejected = false;
    UPROPERTY(Replicated) bool bReset = false;
    bool bReadySent = false, bSelf = false, bDeniedAttempt = false, bCheckSent = false;
    bool bOffer = false, bConnect = false, bSawFirst = false, bRelease = false;
    bool bSawRelease = false, bOfferAgain = false, bSelfAgain = false, bConnectAgain = false;
    bool bSawSecond = false, bResetSent = false;
};

UCLASS()
class UBreakawayRopeProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UBreakawayRopeProbeFeature() { ProbeClass = UBreakawayRopeProbe::StaticClass(); }
};
