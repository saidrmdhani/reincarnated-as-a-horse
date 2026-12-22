#pragma once

#include "Engine/NetSerialization.h"
#include "Foundation/PastureProbe.h"
#include "PaddockFlopRecoveryOrderProbe.generated.h"

// Opt-in test fixture: capture one actual response after network delivery, then
// release it only after the server and owner have observed a subsequent flop.
UCLASS()
class UPaddockFlopRecoveryOrderProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    bool CaptureRecovery(const FVector& At, float Yaw, uint8 Flops);

protected:
    virtual void Drive(AHorseRunner& Self, float Delta) override;

private:
    UFUNCTION(Server, Reliable)
    void ServerMoveDownRider();

    UPROPERTY(Replicated)
    FVector_NetQuantize10 Target = FVector::ZeroVector;
    UPROPERTY(Replicated)
    bool bServerMoved = false;

    FVector CapturedAt = FVector::ZeroVector;
    float CapturedYaw = 0, Since = 0;
    int32 Stage = 0;
    uint8 CapturedFlops = 0;
    bool bArmed = false, bCaptured = false, bReleased = false, bMoveSent = false;
};

UCLASS()
class UPaddockFlopRecoveryOrderProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UPaddockFlopRecoveryOrderProbeFeature() { ProbeClass = UPaddockFlopRecoveryOrderProbe::StaticClass(); }
};
