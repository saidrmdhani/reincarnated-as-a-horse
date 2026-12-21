#pragma once

#include "Foundation/PastureProbe.h"
#include "MudReplicationProbe.generated.h"

// Opt-in network fixture: seeds a persistent coat before a peer joins, waits
// until every participating owner has observed a peer, then resets the field.
UCLASS()
class UMudReplicationProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
protected:
    virtual void Drive(AHorseRunner& Self, float Delta) override;
private:
    UPROPERTY(Replicated) bool bAcknowledged = false;
    bool bSeeded = false, bSawPeer = false, bSent = false;
    UFUNCTION(Server, Reliable) void ServerAcknowledge();
};

UCLASS()
class UMudReplicationProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UMudReplicationProbeFeature() { ProbeClass = UMudReplicationProbe::StaticClass(); }
};
