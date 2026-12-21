#pragma once

#include "CoreMinimal.h"
#include "Foundation/PastureProbe.h"
#include "Foundation/ProbeRules.h"
#include "MeadowReviewProbe.generated.h"

// The four-client review ride. Each client's horse rides review::route(): the first and third by
// join order ride it forward, the second and fourth backward, so riders meet head on for close
// passes. Every client checks its solids against the server, watches each peer go over the crest
// and records how close the nearest peer came. The driving copy passes once its own route is done,
// it has seen all three peers on the hill and passed within 4 m of one, with exactly four horses in
// the world. With -MeadowReviewLate the probe only checks a rejoin: four horses, one per player,
// and solids that match the server.
//
//   ./Tools/MeadowReview/test-session.sh
UCLASS()
class UMeadowReviewProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    // Read by the driving copy on this client from the copies watching each peer.
    bool SawOnHill() const { return bSawOnHill; }
    double Closest() const { return ClosestToLocal; }

protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;
    virtual void Watch(AHorseRunner& Peer, float DeltaTime) override;

private:
    bool SceneReady(FString& Why) const;
    void CheckRejoin(AHorseRunner& Self);

    int32 Role = -1;
    int32 Next = 0;            // Index into this role's waypoints.
    uint8 Gait = 255;
    float Wait = 0;            // Stagger before setting off.
    probe::Progress Progress; // Stuck detection, tested natively in Tools/check Foundation (#83).
    bool bRouteDone = false;
    bool bFinished = false;

    bool bSawOnHill = false;
    double ClosestToLocal = TNumericLimits<double>::Max();
};

UCLASS()
class UMeadowReviewProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UMeadowReviewProbeFeature() { ProbeClass = UMeadowReviewProbe::StaticClass(); }
};
