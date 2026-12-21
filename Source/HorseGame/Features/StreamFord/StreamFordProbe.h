#pragma once

#include "CoreMinimal.h"
#include "Foundation/PastureProbe.h"
#include "StreamFordProbe.generated.h"

namespace genfield { struct Field; }
namespace stream { class Ground; }
namespace streaming { class Streamer; }

// Two riders on the stream. The first by player id wades the ford out and back; the second wades out
// and comes home by the raised route round the spring. With -StreamClosed both take the raised
// route both ways and must never touch the water. Each checks its own horse's footing against the
// built ground and the water depth, and that this client's water and ground match the server's
// digest; the watching copy checks the other horse's footing and only ever fails.
//
//   EXTRA_ARGS="-FieldPatches=3x2" ./Tools/test-server.sh GenerationField StreamFord StreamFordProbe
//   EXTRA_ARGS="-FieldPatches=3x2 -StreamClosed -StreamFlood=35" ./Tools/test-server.sh GenerationField StreamFord StreamFordProbe
UCLASS()
class UStreamFordProbe : public UPastureProbe
{
    GENERATED_BODY()
protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;
    virtual void Watch(AHorseRunner& Peer, float DeltaTime) override;

private:
    bool Track(const genfield::Field& Field, const streaming::Streamer* Tiles, AHorseRunner& Horse, double SinkLimit, double FloatLimit);
    void Plan(const stream::Ground& Stream, bool bFirst, bool bRegional);
    void RecordCrossing(const stream::Ground& Stream, const FVector& At, bool bWet);

    TArray<FVector2D> Route;     // World X/Y waypoints.
    TArray<bool> RouteRaised;    // True while heading to a waypoint on the raised route.
    int32 Next = INDEX_NONE;
    int32 Wades = 0;             // Times the horse crossed the ford's centre line in the water.
    int32 DryCrossings = 0;      // Times it crossed that line on the high loop upstream of the spring.
    double PreviousSide = 0;
    double DeepestWade = 0;
    double LowestGap = TNumericLimits<double>::Max();
    double HighestGap = TNumericLimits<double>::Lowest();
    int32 BankStart = INDEX_NONE;
    int32 SeamCrossings = 0;
    int32 LastSeamSide = 0;
    float AirAtSeam = 0;
    bool bCapturedImpact = false;
};

UCLASS()
class UStreamFordProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UStreamFordProbeFeature() { ProbeClass = UStreamFordProbe::StaticClass(); }
};
