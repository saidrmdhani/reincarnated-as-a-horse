#pragma once

#include "CoreMinimal.h"
#include "Foundation/PastureProbe.h"
#include "WatercourseProbe.generated.h"

// Each client first checks that its carved ground, bog walls and water state match the server's at
// the same replicated step, and that its water effects and voices follow that state (none once a
// dry season has emptied the channels). The first rider by player id then rides onto the marsh's
// firm raised edge and must stand there supported, then turns into the bog and must be refused:
// held outside the soft ground for a second, with its own chest sweep hitting a bog wall. The other
// client watches that rider: it must never see it inside the soft ground, and must see it held.
// With -WatercourseProbeLate (a late joiner, Tools/Watercourse/test-session.sh) a client only
// checks that it rebuilt the server's current step without replaying the earlier ones.
//
//   EXTRA_ARGS="-FieldPatches=4x4" ./Tools/test-server.sh GenerationField Watercourse WatercourseProbe
UCLASS()
class UWatercourseProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    bool SawHeld() const { return bSawHeld; }

protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;
    virtual void Watch(AHorseRunner& Peer, float DeltaTime) override;

private:
    bool Ready();
    bool CheckFlow();

    int32 Leg = 0;
    bool bStood = false;
    float FirmSeconds = 0;
    FString EdgeNote;
    bool bEntered = false;
    float StillSeconds = 0;
    float WatchHeld = 0;
    bool bSawHeld = false;
    bool bFlowChecked = false;
};

UCLASS()
class UWatercourseProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UWatercourseProbeFeature() { ProbeClass = UWatercourseProbe::StaticClass(); }
};
