#pragma once

#include "CoreMinimal.h"
#include "Foundation/PastureProbe.h"
#include "BridgeSpanProbe.generated.h"

class ABridgeSpanActor;
class AHorseRunner;
class UBridgeSpanAction;

// Two riders and the shared bridge, on a fresh site (the server runs with -BridgeSpanNoSave and
// -BridgeSpanTestEvents). The first rider by player id takes bank A, the second bank B.
//   1. Each rides to its own approach and asks to build twice: exactly one build in the history,
//      every other request a duplicate, one deck of the site's bays.
//   2. Both cross over the deck and back at once, on lanes either side of the centre, so they pass
//      on the span and each rides both approaches. Each checks its own footing with its own trace,
//      which must hit a deck component; the watching copy checks the other horse never sinks.
//   3. The first destroys the span through a test event. Both check the deck and rail collision is
//      gone, the abutments remain and debris lies on the banks, then ride home by the return path
//      (the ford, wading no deeper than its limit).
//   4. The second repairs it; the first's repair is a duplicate. Both check the rebuilt deck
//      (generation 2, three events, one deck, no debris) and cross it once more.
// Every step also requires this client's digest of the ledger and collision to match the server's.
//
//   EXTRA_ARGS="-FieldPatches=3x2 -BridgeSpanNoSave -BridgeSpanTestEvents" \
//     ./Tools/test-server.sh GenerationField StreamFord BridgeSpan BridgeSpanProbe
//
// With -BridgeSpanProbeLate -BridgeSpanExpect=Rebuilt|Missing|Intact on a client, the probe only
// checks what a late joiner or a restarted server shows: Tools/BridgeSpan/test-session.sh.
UCLASS()
class UBridgeSpanProbe : public UPastureProbe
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
    virtual void Watch(AHorseRunner& Peer, float DeltaTime) override;

private:
    enum class EStep : uint8
    {
        Wait,
        Ready,
        ToHome,
        BuildReplies,
        WaitPeer,
        Cross,
        Destroy,
        Return,
        Rebuild,
        FinalCross,
        Done,
    };

    void DriveLate(AHorseRunner& Self, const ABridgeSpanActor& Bridge);
    // Steers towards the next waypoint; true once the route is done.
    bool Ride(AHorseRunner& Self);
    // Footing over the span: false (after failing) if the horse is not standing on the deck.
    bool CheckDeck(AHorseRunner& Self, const ABridgeSpanActor& Bridge, float DeltaTime);
    void SetStage(uint8 InStage);
    bool TraceHits(const AHorseRunner& Self, const ABridgeSpanActor& Bridge, const FVector& From, double Depth, const TCHAR* Prefix) const;

    EStep Step = EStep::Wait;
    bool bFirst = false;
    int32 Home = 0; // The bank this rider is on between crossings: 0 is A, 1 is B.
    double Lane = 0;
    TArray<FVector2D> Route;
    int32 Next = 0;
    int32 DeckSamples = 0;
    float Falling = 0;
    float Unmatched = 0; // Seconds this client's digest has differed from the server's.
    bool bDamageSent = false;
    bool bRebuildSent = false;
    int32 RepliesBefore = 0;
    double DeepestWade = 0;
    double LowestGap = TNumericLimits<double>::Max();
    double HighestGap = TNumericLimits<double>::Lowest();
};

UCLASS()
class UBridgeSpanProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UBridgeSpanProbeFeature() { ProbeClass = UBridgeSpanProbe::StaticClass(); }
};
