#pragma once

#include "CoreMinimal.h"
#include "Features/GroundStreaming/GroundStreaming.h"
#include "Foundation/PastureProbe.h"
#include "GlobeEntryProbe.generated.h"

class AGroundStreaming;

// Two riders enter the globe region and ride across the cube-face edge and back on a real server.
// Each driving copy waits until the server has moved its horse to its start, then gallops along its
// lane from face a, across the edge at x = 0, 40 m onto face b, and back past its start.
//
// It fails if its horse falls for over a second (from the start on), is grounded where this client
// has no streamed collision, stands on anything but a streamed tile (a blocker box, a boulder or the
// arena below), drifts from the streamed surface, or if two tiles at different detail levels meet
// at the face edge with uploaded meshes that differ along it. It passes once it has ridden from face
// a to face b and back, seen such a mixed-detail seam, found every tile it revisited with the same
// solids checksum after it was unloaded, kept tile applies within the budget, and watched the peer
// cross onto face b standing on the surface.
//
//   ./Tools/test-server.sh GroundStreaming GlobeEntry GlobeEntryProbe
UCLASS()
class UGlobeEntryProbe : public UPastureProbe
{
    GENERATED_BODY()
protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;
    virtual void Watch(AHorseRunner& Peer, float DeltaTime) override;

private:
    bool Track(const AGroundStreaming& Ground, AHorseRunner& Horse, double SinkLimit, double FloatLimit, float DeltaTime, bool bLocal);
    void Remember(const streaming::Streamer& Stream);

    int32 Leg = 0;         // 0 waiting for the start, 1 out onto face b, 2 back past the start, 3 done.
    float Settled = 0;     // Seconds grounded at the start.
    float Falling = 0;
    bool bSawA = false, bSawB = false, bBackOnA = false, bMixed = false;
    bool bPeerCrossed = false; // Watch copy: the peer stood on face b.
    TMap<FIntPoint, uint64> FirstSolids; // Each tile's solids checksum the first time it held collision.
    TSet<FIntPoint> Unloaded;            // Tiles seen without collision after holding it.
    int32 Revisited = 0, RevisitedDiffer = 0;
    double LowestGap = TNumericLimits<double>::Max();
    double HighestGap = TNumericLimits<double>::Lowest();
};

UCLASS()
class UGlobeEntryProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UGlobeEntryProbeFeature() { ProbeClass = UGlobeEntryProbe::StaticClass(); }
};
