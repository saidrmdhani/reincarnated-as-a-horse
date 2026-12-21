#pragma once

#include "Foundation/PastureProbe.h"
#include "AirControlProbe.generated.h"

UCLASS()
class UAirControlProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
    virtual void Drive(AHorseRunner& Self, float Delta) override;

private:
    UPROPERTY(Replicated) int32 ServerSamples = 0;
    UPROPERTY(Replicated) float ServerNeutralApex = 0;
    UPROPERTY(Replicated) float ServerSteerApex = 0;
    UPROPERTY(Replicated) float ServerNeutralLand = 0;
    UPROPERTY(Replicated) float ServerSteerLand = 0;
    FVector ServerStart = FVector::ZeroVector, Start = FVector::ZeroVector;
    float ServerTop = 0, ServerApex = 0, LocalTop = 0, LocalApex = 0;
    float NeutralApex = 0, NeutralLand = 0, SteerApex = 0, SteerLand = 0;
    float StageTime = 0, SteerTime = 0;
    int32 Stage = 0;
    bool bServerGrounded = false, bServerAirborne = false;
    bool bSawAir = false, bReleased = false, bCaptured = false;
};

UCLASS()
class UAirControlProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UAirControlProbeFeature() { ProbeClass = UAirControlProbe::StaticClass(); }
    virtual void OnWorldBeginPlay(UWorld& World) override;
};
