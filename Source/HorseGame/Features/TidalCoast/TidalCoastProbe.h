#pragma once

#include "CoreMinimal.h"
#include "Foundation/PastureProbe.h"
#include "TidalCoastProbe.generated.h"

// Each client first checks that its carved coast, walls and tide match the server's at the same
// replicated step: the same ground digest, rim and closure walls as planned, closure collision on
// exactly when the tide shuts the shortcut, and a water actor showing that step's surf.
//
// At high water (-TidalCoastAt=High -TidalCoastRate=0) the first rider by player id rides in over
// the land, down the beach and along the low shortcut towards its crest. It must be held there: its
// own chest sweep must hit a closure wall, and it must never get past the crest. It then rides the
// high route over the headland to the inlet landing and must stay dry all the way. The other client
// watches: it must see the rider held at the crest on the bay side, never past it, then at the
// landing.
//
// With -TidalCoastProbeLow at low water (-TidalCoastAt=Low -TidalCoastRate=0) the shortcut is
// open: the first rider rides the low route over the crest to the landing with no wall stopping it,
// and the other client must see it cross. With -TidalCoastProbeLate (a late joiner, see
// Tools/TidalCoast/test-session.sh) a client only checks that it rebuilt the server's current tide.
//
//   EXTRA_ARGS="-FieldPatches=4x4 -TidalCoastAt=High -TidalCoastRate=0" ./Tools/test-server.sh GenerationField TidalCoast TidalCoastProbe
UCLASS()
class UTidalCoastProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    bool SawHeld() const { return bSawHeld; }
    bool SawLanding() const { return bSawLanding; }
    bool SawCrossed() const { return bSawCrossed; }

protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;
    virtual void Watch(AHorseRunner& Peer, float DeltaTime) override;

private:
    bool Ready();
    bool Follow(AHorseRunner& Self, const TArray<FVector2D>& Path, int32& Index, float Reach);

    int32 Leg = 0;
    int32 Waypoint = 0;
    float StillSeconds = 0;
    float WatchHeld = 0;
    bool bSawHeld = false;
    bool bSawLanding = false;
    bool bSawCrossed = false;
    bool bChecked = false;
    // The wall counts the coast plans, worked out once per coast.
    const void* PlannedFor = nullptr;
    int32 PlannedRim = 0, PlannedClosure = 0;
    bool bHeld = false;
    FString Note;
};

UCLASS()
class UTidalCoastProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UTidalCoastProbeFeature() { ProbeClass = UTidalCoastProbe::StaticClass(); }
};
