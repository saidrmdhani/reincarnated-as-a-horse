#pragma once

#include "CoreMinimal.h"
#include "Foundation/PastureProbe.h"
#include "RegionalRideProbe.generated.h"

class AGroundStreaming;

// Repeated out-and-back rides over GlobeEntry's streamed ford. Every client drives its own horse
// and watches the other. Reports streaming counts at start and finish, and rejects stale or changed
// collision on a return. This is a scripted regression, not an unbriefed navigation or FPS test.
UCLASS()
class URegionalRideProbe : public UPastureProbe
{
    GENERATED_BODY()
protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;
    virtual void Watch(AHorseRunner& Peer, float DeltaTime) override;
private:
    bool CheckGround(const AGroundStreaming& Ground, AHorseRunner& Horse, float DeltaTime);
    void Remember(const AGroundStreaming& Ground);
    int32 Leg = 0, Returns = 0, Changed = 0;
    float Settled = 0, Falling = 0;
    bool bPeerOut = false, bPeerBack = false;
    TMap<FIntPoint, uint64> Checksums;
    TSet<FIntPoint> Unloaded;
};

UCLASS()
class URegionalRideProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    URegionalRideProbeFeature() { ProbeClass = URegionalRideProbe::StaticClass(); }
};
