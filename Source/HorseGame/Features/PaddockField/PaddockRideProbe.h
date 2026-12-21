#pragma once

#include "CoreMinimal.h"
#include "Foundation/PastureProbe.h"
#include "PaddockRideProbe.generated.h"

UCLASS()
class UPaddockRideProbe : public UPastureProbe
{
    GENERATED_BODY()
protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;

private:
    TArray<int32> Original;
    float Moving = 0;
    int32 Leg = 0;
    bool bReportedGroup = false;
    bool bJumped = false;
    bool bReturned = false;
};

UCLASS()
class UPaddockRideProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UPaddockRideProbeFeature() { ProbeClass = UPaddockRideProbe::StaticClass(); }
};
