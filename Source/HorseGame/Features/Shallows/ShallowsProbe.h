#pragma once

#include "CoreMinimal.h"
#include "Foundation/PastureProbe.h"
#include "ShallowsProbe.generated.h"

// Each client first checks that it planned the server's colonies (the same digest, count and
// trunks), that it has every palm and mangrove trunk as a collider its own trace hits, that each
// patch -ShallowsBarren names is empty although the same patch has life without the flag, and that
// its kit shows each patch's planned colonies exactly once at that patch's detail.
//
// At low water (-TidalCoastAt=Low -TidalCoastRate=0) the first rider by player id rides in over the
// dunes onto the low-tide shelf, where the shelf's patch shows full detail. It rides back out past
// the landward rim until the patch drops to silhouettes, then returns to the shelf: the patch must
// show the same colonies as on the first visit, once each, and its plan. The other client watches it
// reach the shelf twice. With -ShallowsProbeLate (Tools/Shallows/test-session.sh) a client only
// checks that it rebuilt the server's plan from the replicated request.
//
//   EXTRA_ARGS="-FieldPatches=4x4 -TidalCoastAt=Low -TidalCoastRate=0 -ShallowsBarren=2,3" \
//       ./Tools/test-server.sh GenerationField TidalCoast Shallows ShallowsProbe
UCLASS()
class UShallowsProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    int32 ShelfVisits() const { return Visits; }

protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;
    virtual void Watch(AHorseRunner& Peer, float DeltaTime) override;

private:
    bool Ready();
    bool Follow(AHorseRunner& Self, const TArray<FVector2D>& Path, int32& Index, float Reach);

    bool bChecked = false;
    int32 Leg = 0;
    int32 Waypoint = 0;
    TArray<uint64> FirstVisit;
    int32 RebuildsAtFirst = 0;
    bool bWentFar = false;
    // The watcher's count of the rider's arrivals at the shelf, with a departure between.
    int32 Visits = 0;
    bool bAway = true;
};

UCLASS()
class UShallowsProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UShallowsProbeFeature() { ProbeClass = UShallowsProbe::StaticClass(); }
};
