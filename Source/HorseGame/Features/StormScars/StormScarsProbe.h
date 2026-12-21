#pragma once

#include "CoreMinimal.h"
#include "Foundation/PastureProbe.h"
#include "StormScarsProbe.generated.h"

class ABridgeSpanActor;
class AHorseRunner;
class AStormScars;

// Two riders and the hazards' shared record. The first rider by player id stages each hazard with
// a test event and moves the server's clock; the second repairs the bridge. Every step waits until
// this client's ledger, scars and collision match the server's, then judges this client's own
// scars with stormscars::plan::judge (StormScarsPlan.h, replayed offline by Tools/StormScars):
//   1. Both ride to their bridge approach; the first builds. A Storm weather preset (cosmetic) and
//      a hazard off the field must leave the ledger alone; a second flood is refused as active.
//   2. Flood peak: the ford is too deep, the span is lost with its kit, and the rider hears rushing
//      water with a safe place named. The water recedes: silt, a debris line, the ford open.
//   3. The second rider repairs: no kit, and this client's trace mid-span hits the new deck.
//   4. A gale drops timber the client's own trace lands on; fire, strike, surge, tornado, slide and
//      drought each change a way across; after 250 hours grass returns and the timber is gone.
//
//   EXTRA_ARGS="-FieldPatches=3x2 -BridgeSpanNoSave -StormScarsNoSave -StormScarsTestEvents -StormScarsHourSeconds=0" \
//     ./Tools/test-server.sh GenerationField StreamFord BridgeSpan Weather StormScars StormScarsProbe
//
// -StormScarsProbeGrowth (with GenerationField,Succession,StormScars on 6x1 and
// -StormScarsSeasonHours=1): a fire and a gale reach the living surface once each; the burn loses
// its ground cover and grows it back.
// -StormScarsProbeLate -StormScarsExpect=Lost|Rebuilt checks only what a late joiner or a restarted
// server shows, with no replayed one-shot effect: Tools/StormScars/test-session.sh. Add
// -StormScarsProbeRebuild to ride to bank A and repair a lost span, and -StormScarsExpectRefusal
// to check that a rider's hazard is refused on a server without -StormScarsTestEvents.
UCLASS()
class UStormScarsProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    // How far this rider has got, replicated so the other rider can wait for it.
    UPROPERTY(Replicated)
    uint8 Stage = 0;
    UFUNCTION(Server, Reliable)
    void ServerStage(uint8 InStage);

protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;

private:
    void DriveWater(AHorseRunner& Self, const AStormScars& Scars, float DeltaTime);
    void DriveGrowth(AHorseRunner& Self, const AStormScars& Scars, float DeltaTime);
    void DriveLate(AHorseRunner& Self, const AStormScars& Scars, float DeltaTime);
    void RouteToApproach(const ABridgeSpanActor& Bridge, const class UStreamFordFeature& Stream, int32 Home);
    bool Ride(AHorseRunner& Self, float DeltaTime);
    void SetStage(uint8 InStage);
    // This client's own collision: a trace straight down at (X, Y) from Top hits `Actor` on a
    // component whose name starts with Prefix.
    bool TraceHits(const AHorseRunner& Self, const AActor* Actor, double X, double Y, double Top, const TCHAR* Prefix) const;
    // The checks no core judgement can make: sound, the client's collision, the answers.
    FString ExtraChecks(int32 Step, const AHorseRunner& Self, const AStormScars& Scars) const;

    bool bFirst = false;
    bool bStarted = false;
    bool bSent = false;
    bool bArrived = false;
    int32 Index = -1;     // The plan step under way; -1 before the first.
    uint32 ExpectHour = 0;
    int32 ExpectEvents = 0;
    int32 AnswersBefore = 0;
    int32 ExpectAnswers = 0;
    float Waiting = 0;    // Seconds this step has waited for its state.
    float Settled = 0;    // Late joiner: seconds since its state matched the server's.
    TArray<FVector2D> Route;
    int32 Next = 0;
    float Stuck = 0; // Seconds the horse has barely moved while riding.
    int32 Jumps = 0;
    TArray<FString> Notes;
    FVector BlowdownAt = FVector::ZeroVector; // Where the gale's timber lay, to find it gone later.
    uint32 StartSeason = 0;
    double FireX = 0, FireY = 0; // Growth: where the fire burns.
    int32 CoverBefore = 0; // Growth: cover plants where the fire burns, before it.
    static int32 CoverInBurn(const class ASuccession& Surface, double X, double Y);
};

UCLASS()
class UStormScarsProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UStormScarsProbeFeature() { ProbeClass = UStormScarsProbe::StaticClass(); }
};
