#pragma once

#include "Foundation/PastureProbe.h"
#include "PaddockExpressionProbe.generated.h"

UCLASS()
class UPaddockExpressionProbe : public UPastureProbe
{
    GENERATED_BODY()
protected:
    void Drive(AHorseRunner& Self, float DeltaTime) override;
    void Watch(AHorseRunner& Peer, float DeltaTime) override;

private:
    float Start = -1;
    int32 Stage = 0;
    bool Right = false, Left = false, Held = false, Cancelled = false, ShortCall = false;
    bool bLegacyPressed = false, bLegacyReleased = false;
};

UCLASS()
class UPaddockExpressionProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UPaddockExpressionProbeFeature() { ProbeClass = UPaddockExpressionProbe::StaticClass(); }
};
