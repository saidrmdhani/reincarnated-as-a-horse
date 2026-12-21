#pragma once

#include "Foundation/PastureProbe.h"
#include "PaddockFlopProbe.generated.h"

UCLASS()
class UPaddockFlopProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick) override;
protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;

private:
    int32 Phase = 0;
    float Since = 0;
    FVector Start = FVector::ZeroVector;
    bool bOfferAckSent = false;
    bool bPriorityPressed = false, bPriorityReleased = false, bKeyReleased = false;
    bool bGaitSet = false, bModifierHeld = false, bVotePressed = false, bVoteReleased = false;
    bool bRescuePressed = false, bRescueReleased = false;
    bool bOldPressed = false, bOldReleased = false;
    uint32 RescueRound = 0;
    uint8 GaitBeforeVote = 0;

    UPROPERTY(Replicated)
    bool bSawOffers = false;

    UFUNCTION(Server, Reliable)
    void ServerSawOffers();
};

UCLASS()
class UPaddockFlopProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UPaddockFlopProbeFeature() { ProbeClass = UPaddockFlopProbe::StaticClass(); }
};
