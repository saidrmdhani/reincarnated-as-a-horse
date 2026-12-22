#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Features/StormScars/StormScars.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "Tasks/Task.h"

#include <memory>
#include <optional>
#include <vector>
#include "StormScarsActor.generated.h"

class UAudioComponent;
class UBoxComponent;
class UInstancedStaticMeshComponent;
class USoundAttenuation;

// The Unreal side of StormScars. StormScars.h owns the numbers; see Tools/StormScars/README.md.
namespace StormScarsArt
{
// What the server reads from its command line.
struct FStart
{
    bool bSave = true;        // -StormScarsNoSave turns loading and saving off.
    FString File;             // -StormScarsFile=path, instead of Saved/StormScars-SEED-XxY.txt.
    float HourSeconds = 20;   // -StormScarsHourSeconds=S: one hour of hazard time per S seconds; 0 holds the clock.
    bool bTestEvents = false; // -StormScarsTestEvents: riders may stage hazards and advance the clock.
    FString Scenario;         // -StormScarsScenario=All|BridgeFlood: hazards the server stages itself.
    bool bPlanet = false;     // -StormScarsPlanet: hazards from the planet simulation at the anchor.
    int32 SeasonHours = 0;    // -StormScarsSeasonHours=N: advance Succession one season every N hours.
};
HORSEGAME_API FStart FromCommandLine(const TCHAR* CommandLine);

HORSEGAME_API FLinearColor TintColour(uint8 Tint);
// The same name on every peer, so a horse standing on a scar replicates it as its movement base.
HORSEGAME_API FName PieceName(const stormscars::Piece& Piece);
HORSEGAME_API FTransform ToTransform(const stormscars::Box& Box);
HORSEGAME_API FString Text(const std::string& S);
// The hazards a -StormScarsScenario names, in order: All, BridgeFlood or kinds joined by '+'.
// Unknown names are left out.
HORSEGAME_API std::vector<stormscars::Hazard> ScenarioFrom(const FString& Scenario);

// One instanced batch per shape and tint: its instances and a hash of their boxes.
struct FBatchList
{
    TArray<FTransform> Transforms;
    uint64 Hash = 0;
};
using FBatches = TMap<int32, FBatchList>;
HORSEGAME_API int32 BatchKey(stormscars::Shape Shape, uint8 Tint);
HORSEGAME_API FBatches ToBatches(const std::vector<stormscars::Piece>& Pieces);
// What each batch last showed. Changed records Next and returns the batches to rewrite: new ones,
// different ones and ones that are now empty. Nothing, when nothing showed and nothing shows.
struct HORSEGAME_API FBatchMemo
{
    TMap<int32, uint64> Shown;
    TArray<int32> Changed(const FBatches& Next);
};
} // namespace StormScarsArt

// One ledger event as it replicates: the same integers the core stores.
USTRUCT()
struct FStormScarsEventRep
{
    GENERATED_BODY()
    UPROPERTY()
    uint32 Seq = 0;
    UPROPERTY()
    uint32 Hour = 0;
    UPROPERTY()
    uint8 Kind = 0;
    UPROPERTY()
    uint8 Variant = 0;
    UPROPERTY()
    uint8 Origin = 0;
    UPROPERTY()
    int64 X = 0;
    UPROPERTY()
    int64 Y = 0;
    UPROPERTY()
    int64 Radius = 0;
    UPROPERTY()
    int32 Heading = 0;
    UPROPERTY()
    int32 Intensity = 0;
    UPROPERTY()
    int32 PlanetStep = -1;
    UPROPERTY()
    int32 PlanetCell = -1;
    UPROPERTY()
    uint32 BridgeSeq = 0;
    UPROPERTY()
    bool bVegetation = false;
};

namespace StormScarsArt
{
HORSEGAME_API FStormScarsEventRep ToRep(const stormscars::Event& E);
HORSEGAME_API stormscars::Event FromRep(const FStormScarsEventRep& R);
} // namespace StormScarsArt

// The hazards' shared record and what they leave. The server owns the ledger: it loads the saved
// history before any scar collision exists, accepts hazards from the planet, a scenario or a test
// event (never from a rider's edit or a cosmetic Weather preset), advances the hour, applies each
// hazard's peak once (BridgeSpan damage through ABridgeSpanActor::RequestDamage, Succession
// disturbances through ASuccession::Disturb), saves after every change and replicates the ledger
// whole. Every peer, late joiners included, derives the same scars and collision from it; live
// effects follow the hour, and one-shot effects play only for hazards that arrive live.
UCLASS(NotPlaceable)
class HORSEGAME_API AStormScars : public AActor
{
    GENERATED_BODY()
public:
    AStormScars();
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    static AStormScars* Find(const UWorld* World);
    // Server only, before spawning finishes.
    void Configure(const StormScarsArt::FStart& InStart);

    // Server only. A hazard at the current hour; a zero radius asks the core to site it.
    stormscars::Verdict Propose(stormscars::Event E);
    void AdvanceHours(uint32 Hours);
    bool AllowsTestEvents() const { return Start.bTestEvents; }

    bool IsReady() const { return Terrain.has_value() && bHaveLedger; }
    const stormscars::Ledger& CurrentLedger() const { return Ledger; }
    const stormscars::Terrain* GetTerrain() const { return Terrain ? &*Terrain : nullptr; }
    // The hour with its fraction on this peer.
    double HourNow() const;
    const std::vector<stormscars::Piece>& Scars() const { return Placed; }
    stormscars::Travel TravelNow() const;
    int32 CountPieces(stormscars::Mark Mark) const { return stormscars::count(Placed, Mark); }
    int32 CountSolids(stormscars::Mark Mark) const;
    // This peer's scars against the server's, for the same ledger and bridge state.
    uint64 LocalDigest() const { return PlacedDigest; }
    uint64 AuthorityDigest() const { return ServerScarDigest; }
    bool MatchesAuthority() const;
    // One-shot effects this peer played (a lightning flash, a fracture). A late joiner plays none
    // for the hazards that were already in the ledger when it joined.
    int32 OneShots() const { return OneShotCount; }
    uint32 JoinedAtSeq() const { return JoinSeq; }
    // How many times this peer derived its scars: once per change in what scars() reads, not per hour.
    int32 ScarRebuilds() const { return RebuildCount; }
    // How many of those rebuilds found different pieces and touched colliders or instances.
    int32 ScarRedraws() const { return RedrawCount; }

private:
    UPROPERTY(Replicated)
    int32 Hour = 0;
    UPROPERTY(Replicated)
    double HourStart = 0; // Server world time when this hour began.
    UPROPERTY(Replicated)
    float HourSeconds = 0;
    UPROPERTY(Replicated)
    TArray<FStormScarsEventRep> Events;
    UPROPERTY(Replicated)
    uint64 ServerLedgerDigest = 0;
    // The server's scar digest, with the ledger and bridge state it was derived from.
    UPROPERTY(Replicated)
    uint64 ServerScarDigest = 0;
    UPROPERTY(Replicated)
    uint64 ServerScarKey = 0;

    void BuildTerrain(const class AGenerationField& Field);
    void LoadOrStart();
    void Publish();
    void Save() const;
    bool ReadReplicated();
    void ApplyPeaks();
    void StagePlanet();
    void Place();
    void PlaceEffects(float DeltaSeconds);
    void Show(TMap<int32, TObjectPtr<UInstancedStaticMeshComponent>>& Set, StormScarsArt::FBatchMemo& Memo, const TCHAR* Prefix,
              const std::vector<stormscars::Piece>& Pieces);
    void Join();
    void PlayOneShots();
    void OffsetWater(float DeltaSeconds);
    uint64 BridgeKey() const;
    uint64 ScarKey() const { return genfield::mix(stormscars::scarInputs(Ledger, Ledger.hour) ^ BridgeKey() ^ FieldChecksum); }
    UInstancedStaticMeshComponent* Batch(TMap<int32, TObjectPtr<UInstancedStaticMeshComponent>>& Set, const TCHAR* Prefix, stormscars::Shape Shape, uint8 Tint);

    StormScarsArt::FStart Start;
    stormscars::Ledger Ledger;
    bool bLoaded = false, bHaveLedger = false;
    genfield::Field FieldCopy;
    uint64 FieldChecksum = 0;
    std::optional<stormscars::Terrain> Terrain;
    std::vector<stormscars::Piece> Placed;
    uint64 PlacedKey = 0, PlacedDigest = 0;
    bool bPlaced = false;
    int32 RebuildCount = 0, RedrawCount = 0;
    StormScarsArt::FBatchMemo ScarMemo, EffectMemo;
    float Clock = 0, EffectClock = 0;
    double AnimSeconds = 0;
    uint32 JoinSeq = 0;
    bool bJoined = false;
    uint32 SeenSeq = 0;
    int32 OneShotCount = 0;
    struct FFlash
    {
        uint32 Seq = 0;
        float Left = 0;
    };
    TArray<FFlash> Flashes;
    float WaterOffset = 0;
    float BridgeWait = 0; // Seconds spent waiting for BridgeSpan's site.
    uint32 LastSeasonHour = 0;
    std::vector<stormscars::Hazard> ScenarioQueue;

    // Planet hazards: the server's own copy of the simulation, stepped as hours pass.
    struct FPlanet
    {
        std::shared_ptr<planet::World> World;
        int32 Cell = -1, StartStep = 240;
    };
    std::optional<FPlanet> Planet;
    TOptional<UE::Tasks::TTask<FPlanet>> PlanetTask;

    UPROPERTY()
    TMap<FName, TObjectPtr<UBoxComponent>> Solids;
    UPROPERTY()
    TMap<int32, TObjectPtr<UInstancedStaticMeshComponent>> ScarBatches;
    UPROPERTY()
    TMap<int32, TObjectPtr<UInstancedStaticMeshComponent>> EffectBatches;
};

// Per horse: the rider's danger cues (directional sound plus the same words on screen) and, with
// -StormScarsTestEvents on the server, the test controls a probe or a console uses.
UCLASS()
class HORSEGAME_API UStormScarsRider : public UActorComponent
{
    GENERATED_BODY()
public:
    UStormScarsRider();
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

    // Refused unless the server runs with -StormScarsTestEvents. Radius 0 lets the server site it.
    UFUNCTION(Server, Reliable)
    void ServerTestEvent(uint8 Kind, uint8 Variant, float Intensity, FVector2D At, float Radius, float Heading);
    UFUNCTION(Server, Reliable)
    void ServerTestAdvance(int32 Hours);
    UFUNCTION(Client, Reliable)
    void ClientAnswer(uint8 Verdict, const FString& Why);

    // The answers this rider has had, in order: stormscars::Verdict values.
    TArray<uint8> Answers;
    // The cues this rider has now, loudest first (computed on the owning client).
    std::vector<stormscars::Cue> Cues;

private:
    void Sound(const stormscars::Cue& Cue, float DeltaTime);

    float CueClock = 0;
    struct FVoice
    {
        TWeakObjectPtr<UAudioComponent> Bed; // Auto-destroyed by the engine once it fades out.
        float Next = 0;
    };
    TMap<uint32, FVoice> Voices;
    UPROPERTY()
    TObjectPtr<USoundAttenuation> Far;
    FRandomStream Random{43};
};

// Opt-in on every process: -PastureFeatures=GenerationField,StreamFord,BridgeSpan,StormScars with
// -FieldPatches=3x2, or GenerationField,Succession,StormScars with -FieldPatches=6x1. Add Weather
// for the hazards' sounds.
UCLASS()
class HORSEGAME_API UStormScarsFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void HorseReady(AHorseRunner& Horse) override;
};
