#pragma once

#include "CoreMinimal.h"
#include "Foundation/PastureProbe.h"
#include "UpheavalProbe.generated.h"

// The drill (the probe's default script): a landslide announced from the first step lands on the stand
// point at step 40, then a quake opens a scarp beside the path at step 48. The first rider by player id
// rides to the stand point and waits under the approach cue; when the slide lands the server must take
// it to a reachable refuge, where its feet must rest on the built ground, and its own trace at the stand
// point must hit the raised debris. The second rider watches from a point clear of both events: it must
// see the first rider arrive at the refuge, then ask for a rescue itself and be refused without moving.
// Every client's field must match the server's with the same events applied, and must have seen the
// active effect land. With -UpheavalProbeLate (Tools/Upheaval/test-session.sh) a client joins after
// every event: it must rebuild them all with no active effect replayed, and with Watercourse it must
// find the new island and the closed reach dry below its dam.
//
//   ./Tools/test-server.sh GenerationField Upheaval UpheavalProbe
UCLASS()
class UUpheavalProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    bool SawRescued() const { return bSawRescued; }

protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;
    virtual void Watch(AHorseRunner& Peer, float DeltaTime) override;

private:
    bool Ready();
    bool DriveLate();
    bool DriveScript();
    bool CheckGroundTrace(double X, double Y, const TCHAR* What, FString& Note);

    int32 Leg = 0;
    bool bSawCue = false;
    bool bWasThere = false;
    float SettleSeconds = 0;
    float SeenSeconds = 0;
    bool bSawRescued = false;
    bool bAsked = false;
    float AskedAt = 0;
    FVector AskedFrom = FVector::ZeroVector;
    int32 RefusalsBefore = 0;
};

UCLASS()
class UUpheavalProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UUpheavalProbeFeature() { ProbeClass = UUpheavalProbe::StaticClass(); }
};
