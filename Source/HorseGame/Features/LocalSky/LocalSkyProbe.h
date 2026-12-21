#pragma once

#include "CoreMinimal.h"
#include "Foundation/PastureProbe.h"
#include "LocalSkyProbe.generated.h"

class ALocalSkyState;

// Two riders share one sky. Each client checks that it derives the server's state and history
// from the replicated clock, and that changing its visual quality changes detail but never the
// sun, wind or weather. The lower player id then asks for a clock before the snapshot (refused:
// the clock must not move and both see the refusal), jumps to the next rain (both see the same
// rain, Weather turns to a rain preset and muted riders get a rain cue), switches to the review
// preset (weather history untouched, Weather clear) and back (the physical state returns exactly).
// The leader first holds the sky so a step cannot pass mid-check:
//
//   ./Tools/test-server.sh LocalSky LocalSkyProbe
UCLASS()
class ULocalSkyProbe : public UPastureProbe
{
    GENERATED_BODY()
protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;

private:
    // Compares this client's state and history at the clock with the server's digests. Returns
    // false (after failing) on a mismatch, and false without failing while they are not in yet.
    bool Agrees(const ALocalSkyState& Sky, bool& bFailed);

    int32 Stage = 0;
    float StageTime = 0;
    int32 SerialSeen = 0;
    int32 RefusalsBefore = 0; // Refusals counted before this probe's own bad request.
    int32 RainStep = -1;
    uint64 RainDigest = 0;
    uint64 RainHistory = 0;
    bool bLeader = false;
    bool bHoldAsked = false;
};

UCLASS()
class ULocalSkyProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    ULocalSkyProbeFeature() { ProbeClass = ULocalSkyProbe::StaticClass(); }
};
