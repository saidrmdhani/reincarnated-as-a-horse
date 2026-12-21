#pragma once

#include "Foundation/PastureProbe.h"
#include "GamepadRideProbe.generated.h"

UCLASS()
class UGamepadRideProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;

private:
    FVector DriftStart = FVector::ZeroVector, RideStart = FVector::ZeroVector;
    float InitialYaw = 0, InitialPitch = 0, MenuYaw = 0, MenuPitch = 0, DriftDistance = -1;
    bool bDriftStarted = false, bRideStarted = false, bLowered = false, bGallop = false, bJump = false, bSpin = false;
    bool bPeerRide = false, bPeerJump = false, bPeerSpin = false, bPitch = false, bView = false, bMenuBlocked = false, bKeyboard = false, bMixed = false;
    bool bLandingPulse = false, bImpactPulse = false, bPulseStopped = false, bPeerSilent = true, bKeyboardSilent = false;
};

UCLASS()
class UGamepadRideProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UGamepadRideProbeFeature() { ProbeClass = UGamepadRideProbe::StaticClass(); }
};
