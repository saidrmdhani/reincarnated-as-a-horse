#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Features/BridgeSpan/BridgeSpan.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include <optional>
#include "BridgeSpanActor.generated.h"

class AGenerationField;
class AHorseRunner;
class UBoxComponent;
class UInstancedStaticMeshComponent;

// The Unreal side of BridgeSpan. BridgeSpan.h owns the numbers; see Tools/BridgeSpan/README.md.
namespace BridgeSpanArt
{
// What the server reads from its command line.
struct FRequest
{
    float Downstream = 320;   // -BridgeSpanDownstream=cm: the site from the ford along the channel.
    uint32 Look = 0;          // -BridgeSpanLook=N: the cosmetic seed.
    bool bTestEvents = false; // -BridgeSpanTestEvents: riders may destroy the span with a test event.
    bool bNoSave = false;     // -BridgeSpanNoSave: no saved file is read or written.
    FString File;             // -BridgeSpanFile=path, instead of Saved/BridgeSpan-SEED.txt.
    float StormChance = 0;    // -BridgeSpanStorms=P: chance per 60 s day that weather takes a standing span.
    float DamageAfter = -1;   // -BridgeSpanDamageAfter=s: one server test event that many seconds after start.
    FString Cover;            // -BridgeSpanCover=PineForest: plant BiomeRecipes with the stream's and the bridge's clearances.
};
HORSEGAME_API FRequest FromCommandLine(const TCHAR* CommandLine);
HORSEGAME_API bridgespan::Design DesignFor(const FRequest& Request);

// A part's box as a component transform: location and rotation, unit scale (extents go on the box).
HORSEGAME_API FTransform ToTransform(const bridgespan::Box& Box);
// The same name on every peer, so a horse standing on a part replicates it as its movement base.
HORSEGAME_API FName PartName(const bridgespan::Part& Part);
HORSEGAME_API FLinearColor TintColour(uint8 Tint);
// The context prompt beside the site, or empty when there is nothing to do.
HORSEGAME_API FString PromptFor(bridgespan::Phase Phase);
// What the rider who asked is told.
HORSEGAME_API FString ResultText(bridgespan::Verdict Verdict, bridgespan::Phase Phase);

HORSEGAME_API TArray<int64> PackSite(const bridgespan::Site& Site);

inline constexpr double BuildReach = 1500;  // A rider must be this close to the site centre to build or repair.
inline constexpr double PromptReach = 1100; // The prompt shows this close.
} // namespace BridgeSpanArt

// One accepted event of the bridge's ordered history, as it replicates.
USTRUCT()
struct FBridgeSpanEvent
{
    GENERATED_BODY()
    UPROPERTY()
    int64 Seq = 0;
    UPROPERTY()
    int64 Tick = 0;
    UPROPERTY()
    uint8 Action = 0;
    UPROPERTY()
    uint8 Cause = 0;
    UPROPERTY()
    int64 Actor = 0;
};

// The shared bridge. The server owns its ledger: it finds the site on the carved stream, restores the
// saved history before any collision exists, decides every build and damage, saves after each one
// and replicates the site and the ordered history. Every peer, late joiners included, replays that
// history and places the same parts: net-addressable, deterministically named, Static box
// components for the physical span, and instanced timber for the look (not on a dedicated server).
UCLASS(NotPlaceable)
class HORSEGAME_API ABridgeSpanActor : public AActor
{
    GENERATED_BODY()
public:
    ABridgeSpanActor();
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    static ABridgeSpanActor* Find(const UWorld* World);
    // Server only, before spawning finishes.
    void Configure(const BridgeSpanArt::FRequest& InRequest);

    // Server only. A rider's build or repair; refused if the span stands, or the rider is not at the site.
    bridgespan::Verdict RequestBuild(const AHorseRunner& Rider);
    // Server only. Damage from a test event or the weather.
    bridgespan::Verdict RequestDamage(bridgespan::Cause Cause, uint32 Actor);
    bool AllowsTestEvents() const { return Request.bTestEvents; }

    // True once this peer has placed the parts for the current history.
    bool IsPlaced() const { return Ledger.has_value() && bPlaced && PlacedLedger == Ledger->digest(); }
    const bridgespan::Site* GetSite() const { return Ledger ? &Ledger->site() : nullptr; }
    bridgespan::State GetState() const { return Ledger ? Ledger->state() : bridgespan::State{}; }
    const bridgespan::Design& GetDesign() const { return Design; }
    int32 HistoryLength() const { return Ledger ? int32(Ledger->history().size()) : 0; }
    // The ledger and the physical parts; a client whose value differs from the server's is out of step.
    uint64 LocalDigest() const { return Placed; }
    uint64 AuthorityDigest() const { return ServerDigest; }
    bool DigestMatches() const { return bPlaced && ServerDigest != 0 && Placed == ServerDigest; }
    int32 CountSolids(bridgespan::Kind Kind) const;
    int32 CountLooks(bridgespan::Kind Kind) const { return LookCounts[size_t(Kind)]; }

private:
    UPROPERTY(ReplicatedUsing = OnRep_Bridge)
    TArray<int64> SiteValues;
    UPROPERTY(ReplicatedUsing = OnRep_Bridge)
    TArray<FBridgeSpanEvent> History;
    UPROPERTY(Replicated)
    uint32 Look = 0;
    UPROPERTY(Replicated)
    uint64 ServerDigest = 0;

    UFUNCTION()
    void OnRep_Bridge();

    void ServerStart(AGenerationField& Field, const stream::Ground& Stream);
    void Publish();
    void Place(const genfield::Field& Field);
    void SaveLedger() const;
    FString SavePath() const;
    uint64 NowTick() const;
    void SpawnCover(const AGenerationField& Field, const stream::Ground& Stream);

    BridgeSpanArt::FRequest Request;
    bridgespan::Design Design;
    std::optional<bridgespan::Ledger> Ledger;
    bool bRefused = false;
    bool bPlaced = false;
    uint64 Placed = 0;          // LocalDigest of what is placed.
    uint64 PlacedField = 0;     // The field checksum the parts were placed on.
    uint64 PlacedLedger = 0;    // The ledger digest the parts were placed for.
    uint64 SessionBase = 0;     // The last event's tick when the server started; the session clock adds to it.
    double DayClock = 0;
    uint64 Day = 0;
    bool bDamageFired = false;
    int32 LookCounts[16] = {}; // By bridgespan::Kind.

    UPROPERTY()
    TMap<FName, TObjectPtr<UBoxComponent>> Solids;
    UPROPERTY()
    TArray<TObjectPtr<UInstancedStaticMeshComponent>> Looks; // One per tint, client only.
};

// Per horse: the context prompt beside the site and the rider's build or repair (F). The server
// answers the asking rider; everyone sees the result through the replicated history.
UCLASS()
class HORSEGAME_API UBridgeSpanAction : public UActorComponent
{
    GENERATED_BODY()
public:
    UBridgeSpanAction();
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

    UFUNCTION(Server, Reliable)
    void ServerBuild();
    // Refused unless the server runs with -BridgeSpanTestEvents.
    UFUNCTION(Server, Reliable)
    void ServerTestDamage();
    UFUNCTION(Client, Reliable)
    void ClientResult(uint8 Verdict, uint8 Phase);

    // The replies this rider has had, in order: Verdict values.
    TArray<uint8> Results;
    FString Prompt; // What the prompt shows now, for probes and tests.
};

// Opt-in on every process: -PastureFeatures=GenerationField,StreamFord,BridgeSpan with -FieldPatches=3x2.
UCLASS()
class HORSEGAME_API UBridgeSpanFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void HorseReady(AHorseRunner& Horse) override;
};
