#pragma once

#include "CoreMinimal.h"
#include "Foundation/PastureProbe.h"
#include "StrataProbe.generated.h"

class AGenerationField;

// Two riders meet one fault scarp from opposite sides (the third acceptance check). The first by
// player id starts on the uplifted block, rides along the track and drops over the scarp: its own
// fall must equal the throw the history gave, as must the built ground on both sides. The second
// rides round the fixture on the arena floor, enters on the low side and rides at the scarp: it
// must be stopped there (the rejected action), and its own capsule sweep towards the scarp must hit
// the generation field's ground, so the client has the collision and not only server corrections.
// Both check that this client's strata digest matches the server's; the watching copies check the
// other horse's footing on the built ground and only ever fail.
//
//   EXTRA_ARGS="-FieldPatches=3x2 -FieldPreset=Flat -StrataFault" ./Tools/test-server.sh GenerationField Strata StrataFaultProbe
UCLASS()
class UStrataFaultProbe : public UPastureProbe
{
    GENERATED_BODY()
protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;
    virtual void Watch(AHorseRunner& Peer, float DeltaTime) override;

private:
    bool Track(const AGenerationField& Field, AHorseRunner& Horse, double SinkLimit, double FloatLimit);

    TArray<FVector2D> Route;
    int32 Next = INDEX_NONE;
    bool bDescender = false;
    double HighZ = 0, LowZ = 0;
    int32 HighSamples = 0, LowSamples = 0;
    double ClosestToScarp = TNumericLimits<double>::Max();
    float StillFor = 0;
    double LowestGap = TNumericLimits<double>::Max();
    double HighestGap = TNumericLimits<double>::Lowest();
};

UCLASS()
class UStrataFaultProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UStrataFaultProbeFeature() { ProbeClass = UStrataFaultProbe::StaticClass(); }
};
