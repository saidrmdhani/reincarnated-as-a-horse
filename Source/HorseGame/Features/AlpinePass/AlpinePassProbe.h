#pragma once

#include "CoreMinimal.h"
#include "Foundation/PastureProbe.h"
#include "AlpinePassProbe.generated.h"

// Two riders and a thaw, server-authoritative. The first rider rides in from the arena through the
// snow-free forest, past the moraine and up the icefall's switchbacks into the snow, checking every
// frame that its hooves stand on the surface the pass draws (no invisible ledge, no sinking). At
// the top it asks for a thaw (accepted) and at once for another (refused: one spell every 3 s),
// waits until its own rebuild matches the server's digest with more crevasses exposed, then rides
// back down across the detail seams to the forest. The second rider waits at the start, sees the
// refusal counted and the same digest, and watches the first climb and return.
//
//   ./Tools/test-server.sh AlpinePass AlpinePassProbe
UCLASS()
class UAlpinePassProbe : public UPastureProbe
{
    GENERATED_BODY()
protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;

private:
    bool Ride(AHorseRunner& Self, float DeltaTime, bool bDown);
    int32 Role = -1;
    int32 Phase = 0;
    int32 Target = 0;
    float PhaseStart = 0;
    float BestDistance = 1e9f, BestAt = 0;
    int32 ExposedBefore = -1;
    int32 Grounded = 0, OffSurface = 0;
    double WorstGap = 0, WorstSeamGap = 0;
    int32 SeamsCrossed = 0, LastTile = -1;
    double PeerTop = -1e9;
    bool bPeerClimbed = false;
};

UCLASS()
class UAlpinePassProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UAlpinePassProbeFeature() { ProbeClass = UAlpinePassProbe::StaticClass(); }
};
