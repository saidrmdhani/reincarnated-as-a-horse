#pragma once

#include "Foundation/PastureProbe.h"
#include "PaddockGripSelectionProbe.generated.h"

class APaddockToy;

// Two clients exercise the normal bite and release keys against server fixtures.
UCLASS()
class UPaddockGripSelectionProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
protected:
    virtual void Drive(AHorseRunner& Self, float Delta) override;
private:
    UFUNCTION(Server, Reliable) void Ready();
    UFUNCTION(Server, Reliable) void ServerSawBoth();
    UFUNCTION(Server, Reliable) void ServerPrepareUnavailable();
    UFUNCTION(Server, Reliable) void ServerCheckUnavailable();

    UPROPERTY(Replicated) TObjectPtr<APaddockToy> Near;
    UPROPERTY(Replicated) TObjectPtr<APaddockToy> Far;
    UPROPERTY(Replicated) uint8 Role = 255;
    UPROPERTY(Replicated) double Start = 0;
    UPROPERTY(Replicated) bool bSetupFailed = false;
    UPROPERTY(Replicated) bool bBothSeen = false;
    UPROPERTY(Replicated) bool bUnavailableReady = false;
    UPROPERTY(Replicated) bool bUnavailableChecked = false;
    bool bReady = false, bSent = false, bPressed = false, bReleased = false;
    bool bSawBoth = false, bReleasePressed = false, bReleaseReleased = false;
    bool bPrepareSent = false, bRetryPressed = false, bRetryReleased = false, bCheckSent = false, bDone = false;
    double RetryAt = 0;
};

UCLASS()
class UPaddockGripSelectionProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UPaddockGripSelectionProbeFeature() { ProbeClass = UPaddockGripSelectionProbe::StaticClass(); }
};
