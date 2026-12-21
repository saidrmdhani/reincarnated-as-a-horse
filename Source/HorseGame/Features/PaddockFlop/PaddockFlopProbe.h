#pragma once

#include "Foundation/PastureProbe.h"
#include "PaddockFlopProbe.generated.h"

UCLASS()
class UPaddockFlopProbe : public UPastureProbe
{
    GENERATED_BODY()
protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;

private:
    int32 Phase = 0;
    float Since = 0;
    FVector Start = FVector::ZeroVector;
};

UCLASS()
class UPaddockFlopProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UPaddockFlopProbeFeature() { ProbeClass = UPaddockFlopProbe::StaticClass(); }
};
