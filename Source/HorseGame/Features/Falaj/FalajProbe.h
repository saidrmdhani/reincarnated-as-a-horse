#pragma once

#include "Foundation/PastureProbe.h"
#include "FalajProbe.generated.h"

UCLASS()
class UFalajProbe : public UPastureProbe
{
    GENERATED_BODY()
protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;

private:
    int32 Step = 0;
    bool bOperator = false;
    bool bLinedUp = false;
    double TurnedAt = 0;
    FQuat StartRotation = FQuat::Identity;
    FQuat StopRotation = FQuat::Identity;
    FString FilmFolder;
    int32 FilmFrame = 0;
    double NextFrame = 0;
};

UCLASS()
class UFalajProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UFalajProbeFeature() { ProbeClass = UFalajProbe::StaticClass(); }
};
