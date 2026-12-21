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
    UFUNCTION(Server, Reliable)
    void ServerMarkThirdFlop();
    UFUNCTION(Server, Reliable)
    void ServerAckPeerThirdFlop();
    UFUNCTION(Server, Reliable)
    void ServerRaiseForFallback();
    UFUNCTION(Server, Reliable)
    void ServerTriggerBounds();
    UFUNCTION(Server, Reliable)
    void ServerCheckBounds(uint32 BeforeRecovery);

    UPROPERTY(Replicated)
    uint8 Samples = 0;
    UPROPERTY(Replicated)
    bool bThirdFlop = false;
    UPROPERTY(Replicated)
    bool bPeerThirdFlopObserved = false;
    UPROPERTY(Replicated)
    bool bBoundsRecovered = false;
    UPROPERTY(Replicated)
    bool bBoundsChecked = false;
    int32 Stage = 0;
    float Since = 0;
    bool bReleased = false, bSampled = false, bPeerDown = false, bPeerBounds = false;
    bool bPeerAckSent = false;
    bool bWaitingForBounds = false;
    uint32 RescueRound = 0, RescueRevision = 0, FreshRound = 0, FallbackRevision = 0;
    uint32 BoundsBefore = 0, ServerBoundsBefore = 0, BoundsAfter = 0;
};

UCLASS()
class UPaddockFlopRapidProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UPaddockFlopRapidProbeFeature() { ProbeClass = UPaddockFlopRapidProbe::StaticClass(); }
};
