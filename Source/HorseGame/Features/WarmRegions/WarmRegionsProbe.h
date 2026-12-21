#pragma once

#include "CoreMinimal.h"
#include "Foundation/PastureProbe.h"
#include "WarmRegionsProbe.generated.h"

// Two riders on the warm ride, each checking what its own client built against the server's digests.
// The first follows the trail to the split rock, checks its collision with its own trace, and walks
// into the spring's hollow by the pool. The second checks that no dry patch holds a pool, then
// climbs the tallest dune and must stand on it above the ground it covers, on its own collision.
//
//   EXTRA_ARGS="-FieldPatches=4x1 -SuccessionNoSave" ./Tools/test-server.sh GenerationField Succession WarmRegions WarmRegionsProbe
// A rendered client with -WarmRegionsViews saves its camera at each waypoint and at the goal.
UCLASS()
class UWarmRegionsProbe : public UPastureProbe
{
    GENERATED_BODY()
protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;

private:
    int32 Role = -1;
    int32 Phase = 0;
    float PhaseStart = 0;
    TArray<FVector2D> Route; // Waypoints still to reach; the last is the goal.
    FVector2D Goal = FVector2D::ZeroVector;
    double Lift = 0;         // Role 1: how far the dune raises the ground at the goal.
    double Closest = 0;      // Nearest approach to the current waypoint, and when it last improved.
    float Improved = 0;
    float Logged = 0;
    int32 Shots = 0;
};

UCLASS()
class UWarmRegionsProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UWarmRegionsProbeFeature() { ProbeClass = UWarmRegionsProbe::StaticClass(); }
};
