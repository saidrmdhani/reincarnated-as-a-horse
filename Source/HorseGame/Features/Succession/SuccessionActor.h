#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Features/Succession/Succession.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "Tasks/Task.h"

#include <vector>
#include "SuccessionActor.generated.h"

class AGenerationField;
class UHierarchicalInstancedStaticMeshComponent;
class UShapeComponent;
class UStaticMesh;

namespace SuccessionArt
{
// The families and biomes every peer grows from. Siblings (#38, #39, #41, #43) add theirs from
// their feature's Initialize, on every peer, before the first plan: Registry().addFamily(...).
HORSEGAME_API succession::Registry& Registry();

// What the server reads from its command line before anything is loaded or replicated.
struct FStart
{
    bool bRoute = true;         // -SuccessionRoute=0 grows from field weights alone.
    uint32 Seasons = 8;         // -SuccessionSeasons=N: history before play, when nothing is saved.
    FString Scenario;           // -SuccessionScenario=Drought|Storm|History.
    float SeasonSeconds = 0;    // -SuccessionSeasonSeconds=S: one season per S seconds of play; 0 pauses.
    bool bSave = true;          // -SuccessionNoSave turns loading and saving off.
    FString File;               // -SuccessionFile=path; the removed ids go to path.removed.
};
HORSEGAME_API FStart FromCommandLine(const TCHAR* CommandLine);
// The ledger a fresh world starts with: the seasons and the scenario's spells and disturbances.
HORSEGAME_API succession::Ledger StartLedger(const FStart& Start, uint64 Seed, const genfield::Layout& Layout);
HORSEGAME_API succession::Settings SettingsFor(bool bRoute);

// Sibling seam (#38 warm regions): adjusts the settings every plan grows from, after the route. Set
// it on every peer before the first plan, for example from your feature's Initialize, and clear it
// in Deinitialize. It must be a pure function of the field, identical on every peer.
HORSEGAME_API std::function<void(succession::Settings&, const genfield::Field&)>& SettingsHook();

// Sibling seam (#38): families whose living trees a sibling draws itself. Succession still grows
// them, keeps their ids, stages and collision, and draws their dead stages; it only skips their
// living tree instances. Empty by default.
HORSEGAME_API std::vector<std::string>& ClaimedFamilies();
} // namespace SuccessionArt

USTRUCT()
struct FSuccessionSpellRep
{
    GENERATED_BODY()
    UPROPERTY()
    int32 From = 0;
    UPROPERTY()
    int32 To = 0;
    UPROPERTY()
    double Moisture = 0;
    UPROPERTY()
    double Warmth = 0;
};

USTRUCT()
struct FSuccessionDisturbanceRep
{
    GENERATED_BODY()
    UPROPERTY()
    uint8 Kind = 0;
    UPROPERTY()
    int32 Season = 0;
    UPROPERTY()
    double X = 0;
    UPROPERTY()
    double Y = 0;
    UPROPERTY()
    double Radius = 0;
    UPROPERTY()
    double Intensity = 0;
    UPROPERTY()
    double Heading = 0;
};

USTRUCT()
struct FSuccessionRemovalRep
{
    GENERATED_BODY()
    UPROPERTY()
    uint64 Id = 0;
    UPROPERTY()
    int32 TileX = 0;
    UPROPERTY()
    int32 TileY = 0;
    UPROPERTY()
    int32 Season = 0;
};

// The living surface on every patch of the generation field: BiomeRecipes placement grown through
// the ledger's history. The server owns the ledger and replicates it whole (season, spells,
// disturbances, removals); every peer, the dedicated server included, grows the same plants and
// builds the same collision from it on a background task. Late joiners receive the ledger and
// grow the present without replaying any one-shot effect.
// Use it instead of BiomeRecipes, MeadowCover, RockCover and WoodlandCover, not beside them.
UCLASS(NotPlaceable)
class HORSEGAME_API ASuccession : public AActor
{
    GENERATED_BODY()
public:
    ASuccession();
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    static ASuccession* Find(const UWorld* World);
    // Server only, before spawning finishes.
    void Configure(const SuccessionArt::FStart& Start);

    // Server only. A bite at a muzzle position: checked against the latest grown patches and the
    // ledger, then recorded and saved. Returns false with the reason when refused.
    bool TryGraze(const FVector& Muzzle, FString& Why, uint64& Eaten);
    // Server only. The API for #43 and other siblings: a persistent disturbance at the current season.
    bool Disturb(const succession::Disturbance& D, FString& Why);
    // Server only. Advances history and saves.
    void AdvanceSeasons(uint32 Seasons);

    bool IsBuilt() const { return bBuilt; }
    // The ledger this peer has: the server's own, or the one rebuilt from replication.
    const succession::Ledger& CurrentLedger() const { return Ledger; }
    // The ledger the components in place were grown from.
    uint64 BuiltLedgerDigest() const { return BuiltLedger; }
    uint64 AuthorityLedgerDigest() const { return ServerLedgerDigest; }
    // A digest of every patch's life (trees, cover, solids). The server replicates its own.
    uint64 LifeDigest() const { return LocalDigest; }
    uint64 AuthorityDigest() const { return ServerDigest; }
    // The ledger digest the server's AuthorityDigest was grown from.
    uint64 AuthorityDigestLedger() const { return ServerDigestLedger; }
    // True once this peer has grown exactly the server's current ledger and agrees with its life.
    bool MatchesAuthority() const
    {
        return bBuilt && ServerLedgerDigest != 0 && BuiltLedger == ServerLedgerDigest && ServerDigestLedger == ServerLedgerDigest && LocalDigest == ServerDigest;
    }
    const std::vector<succession::PatchLife>& Lives() const { return Grown; }
    int32 SolidCount() const { return Solids.Num(); }

    static constexpr float GroundCull = 4200;
    static constexpr float UnderstoryCull = 3500;
    static constexpr float TreeCull = 6000;
    static constexpr float WindEnd = 3000;

private:
    void Plan(const AGenerationField& Field);
    void Apply(std::vector<succession::PatchLife>&& Lives, uint64 Seed);
    void AddSolid(const biome::Solid& Solid);
    UHierarchicalInstancedStaticMeshComponent* Batch(UStaticMesh* Mesh, biome::Layer Layer, const FLinearColor* Colour);
    // Server: copies the ledger into the replicated arrays and saves it.
    void Publish();
    void LoadOrStart(const AGenerationField& Field);
    // Client: rebuilds the ledger from the replicated arrays. False while they disagree with the
    // replicated digest (a partial update).
    bool ReadReplicated(uint64 Seed);

    UPROPERTY(Replicated)
    bool bRoute = true;

    UPROPERTY(Replicated)
    int32 Season = 0;

    UPROPERTY(Replicated)
    TArray<FSuccessionSpellRep> Spells;

    UPROPERTY(Replicated)
    TArray<FSuccessionDisturbanceRep> Disturbances;

    UPROPERTY(Replicated)
    TArray<FSuccessionRemovalRep> Removals;

    // The server's ledger digest, so a client knows when its copy is whole.
    UPROPERTY(Replicated)
    uint64 ServerLedgerDigest = 0;

    // The server's life digest once it has grown that ledger.
    UPROPERTY(Replicated)
    uint64 ServerDigest = 0;

    UPROPERTY(Replicated)
    uint64 ServerDigestLedger = 0;

    UPROPERTY()
    TArray<TObjectPtr<UShapeComponent>> Solids;

    UPROPERTY()
    TArray<TObjectPtr<UHierarchicalInstancedStaticMeshComponent>> Batches;

    SuccessionArt::FStart Start;
    succession::Ledger Ledger;
    std::vector<succession::PatchLife> Grown;
    bool bLoaded = false;
    bool bWaiting = false;
    bool bBuilt = false;
    uint64 LocalDigest = 0;
    uint64 BuiltLedger = 0;
    uint64 PlannedLedger = 0;
    uint64 PlannedField = 0;
    uint64 AppliedField = 0;
    float SeasonClock = 0;
    FString LedgerPath, RemovedPath;
    TWeakObjectPtr<AGenerationField> Ground;
    struct FPending
    {
        uint64 Seed = 0, Field = 0, LedgerDigest = 0;
        UE::Tasks::TTask<std::vector<succession::PatchLife>> Task;
    };
    TOptional<FPending> Pending;
};

// A horse's mouth: M grazes where the horse stands, if it is still or walking. The server decides;
// the rider hears why a bite was refused. G is PaddockMouth's bite, so both slices can run together.
inline constexpr double SuccessionChewSeconds = 2; // The server accepts one bite per horse this often.
UCLASS()
class HORSEGAME_API USuccessionGrazer : public UActorComponent
{
    GENERATED_BODY()
public:
    USuccessionGrazer();
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    // A press of M on the owning client.
    void RequestGraze();

    UFUNCTION(Server, Reliable)
    void ServerGraze();

    // Where this horse's muzzle reaches the ground.
    FVector Muzzle() const;
    // Why this horse may not graze now, or null. Slack widens the speed limit for the server.
    const TCHAR* Refusal(double Slack = 0) const;

    int32 AcceptedBites() const { return Accepted; }
    int32 RefusedBites() const { return Refused; }
    // Set on the rider for its last answer from the server.
    FString LastAnswer;
    uint64 LastEaten = 0;
    int32 Answers = 0;

private:
    UFUNCTION(Client, Reliable)
    void ClientAnswer(bool bAccepted, const FString& Reason, uint64 Eaten);

    UPROPERTY(Replicated)
    int32 Accepted = 0;

    UPROPERTY(Replicated)
    int32 Refused = 0;

    // Server only: when this horse's last bite was accepted. Every accepted bite saves and regrows.
    double LastBite = -1e9;
};

// Opt-in on every process: -PastureFeatures=GenerationField,Succession (and -FieldPatches=6x1 on
// the server for the whole ride).
UCLASS()
class USuccessionFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void HorseReady(AHorseRunner& Horse) override;
};
