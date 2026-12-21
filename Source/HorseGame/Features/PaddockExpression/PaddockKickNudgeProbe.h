#pragma once

#include "Foundation/PastureProbe.h"
#include "PaddockKickNudgeProbe.generated.h"

// Two ordinary riders: one kicks, the other remains standing and rides away.
UCLASS()
class UPaddockKickNudgeProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
protected:
    virtual void Drive(AHorseRunner& Self, float Delta) override;
private:
    UFUNCTION(Server, Reliable) void Ready(bool bWithView);
    UFUNCTION(Server, Reliable) void CheckProtection();
    UFUNCTION(Server, Reliable) void CheckExpiry();
    UFUNCTION(Server, Reliable) void ReadyForView();
    UPROPERTY(Replicated) int32 Lane = INDEX_NONE;
    UPROPERTY(Replicated) double Start = 0;
    UPROPERTY(Replicated) bool bServerSawNudge = false;
    UPROPERTY(Replicated) bool bProtected = false;
    UPROPERTY(Replicated) bool bExpired = false;
    UPROPERTY(Replicated) double ViewStart = 0;
    bool bReady = false, bSent = false, bPressed = false, bReleased = false;
    bool bClientSawNudge = false, bChecked = false, bExpiryChecked = false, bDone = false;
    bool bViewReady = false, bViewSent = false, bViewPressed = false, bViewReleased = false, bViewCaptured = false;
    bool bWantsView = false;
    void CaptureView(AHorseRunner& Self);
};

UCLASS()
class UPaddockKickNudgeProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UPaddockKickNudgeProbeFeature() { ProbeClass = UPaddockKickNudgeProbe::StaticClass(); }
};
