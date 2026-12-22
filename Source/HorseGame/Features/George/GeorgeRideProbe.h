#pragma once

#include "Features/George/Farm.h"
#include "Features/George/GeorgeProbe.h"
#include "GeorgeRideProbe.generated.h"

// A rider trots round George's yard while he works, for the 80 FPS check. It passes once he has been
// on screen for five seconds. With -GeorgeShots a lone rider instead stands near him at each act of
// the day and takes a screenshot (Tools/George/review.sh).
UCLASS()
class UGeorgeRideProbe : public UGeorgeProbeBase
{
    GENERATED_BODY()
public:
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;

protected:
    virtual void Drive(AHorseRunner& Self, float Delta) override;

private:
    void Ride(AHorseRunner& Self, const AGeorge& George, float Delta);
    void Shoot(AHorseRunner& Self, const AGeorge& George);
    // Stands where the camera sees a point on the ground from the side of `Yaw` with the clearest view.
    void Frame(AHorseRunner& Self, const george::Vec& Point, double Yaw);

    int32 Leg = 0;
    float Ridden = 0, OnScreen = 0;

    TSet<FString> Taken;
    FString Shot;
    double ShootAt = 0, FirstShotAt = 0;
};

UCLASS()
class UGeorgeRideProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UGeorgeRideProbeFeature() { ProbeClass = UGeorgeRideProbe::StaticClass(); }
};
