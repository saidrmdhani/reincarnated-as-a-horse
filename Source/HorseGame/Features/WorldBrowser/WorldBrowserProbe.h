#pragma once

#include "CoreMinimal.h"
#include "Features/WorldBrowser/WorldBrowser.h"
#include "Foundation/PastureProbe.h"
#include "WorldBrowserProbe.generated.h"

// Two riders on the GlobeEntry route with the world browser (run on a dedicated server):
//   1. Both clients rebuild the host's world and match its digest at the target step.
//   2. Each client asks to replace and to pause the generation; the server refuses both with a
//      reason, and the seed, generation and pause state stay as they were. A listen host's own
//      pause and resume are accepted instead.
//   3. Riding on: captions stay off until switched on, then caption the wind under the horse; high
//      contrast captions keep 7:1 over a bright sky.
//   4. Open the browser: technical layers are hidden, the rider's reach follows its outlet, biome and
//      sky layers read the cell, zooming keeps focus and bearing, reduced motion cuts instantly and
//      normal motion eases, and returning restores the camera yaw even after it was moved.
// ./Tools/test-server.sh GroundStreaming GlobeEntry WorldBrowser WorldBrowserProbe
// ./Tools/test-server.sh --listen GroundStreaming GlobeEntry WorldBrowser WorldBrowserProbe
UCLASS()
class UWorldBrowserProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    // A listen host rides too: drive its own horse as well (UPastureProbe ticks only on clients).
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;

private:
    int32 Phase = 0;
    float PhaseTime = 0;
    int32 SeedBefore = 0;
    int32 GenerationBefore = 0;
    bool bPausedBefore = false;
    int32 RepliesBefore = 0;
    worldbrowser::Options Original;
    FString Rejection;
    FString CaptionSeen;
    FString Readout;
    float Settled = 0;

    void Next() { ++Phase, PhaseTime = 0; }
};

UCLASS()
class UWorldBrowserProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UWorldBrowserProbeFeature() { ProbeClass = UWorldBrowserProbe::StaticClass(); }
};
