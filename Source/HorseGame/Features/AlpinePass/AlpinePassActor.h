#pragma once

#include "Components/ActorComponent.h"
#include "CoreMinimal.h"
#include "Features/AlpinePass/AlpineCover.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "Tasks/Task.h"

#include <memory>
#include <vector>
#include "AlpinePassActor.generated.h"

class UProceduralMeshComponent;
class UShapeComponent;
class UHierarchicalInstancedStaticMeshComponent;

namespace AlpinePassArt
{
// The snapshot the pass reads, as PlanetGround's flags: -PlanetSeed=73 -PlanetDepth=4
// -PlanetStep=240, and -AlpineHistory=320 steps of history after it.
struct FStart
{
    uint32 Seed = 73;
    int32 Depth = 4;
    int32 Step = 240;
    int32 History = 320;
};
HORSEGAME_API FStart FromCommandLine(const TCHAR* CommandLine);
// Adds the treeline, boreal and alpine families and biomes to Succession's shared registry, once.
HORSEGAME_API void RegisterWithSuccession();
// The share of a backdrop peak's height where its snow starts, from the pass's snowline (a
// climatic fraction): the peaks stand above the pass, so the line is compressed into their upper part.
inline double BackdropSnowLine(double PassSnowline) { return 0.3 + 0.65 * FMath::Clamp(PassSnowline, 0.0, 1.0); }
// What the server refuses, before the ledger's own rules.
inline constexpr double SpellCooldown = 3; // Seconds between one rider's spells.
} // namespace AlpinePassArt

USTRUCT()
struct FAlpineSpellRep
{
    GENERATED_BODY()
    UPROPERTY()
    uint8 Kind = 0;
    UPROPERTY()
    int32 Steps = 0;
    UPROPERTY()
    double Delta = 0;
};

// Everything one build produced, made on a background task and applied on the game thread.
struct FAlpineBuilt
{
    std::shared_ptr<const alpine::Transect> Transect;
    std::shared_ptr<const alpine::Pass> Pass;
    std::vector<alpine::Tile> Tiles;
    alpine::Rocks Rocks;
    alpine::Woods Woods;
    std::vector<alpine::DecoItem> Decos;
    uint64 LedgerDigest = 0;
    FString Error;
};

// The alpine pass beside the arena: server-owned ledger, rebuilt identically on every peer.
UCLASS(NotPlaceable)
class HORSEGAME_API AAlpinePass : public AActor
{
    GENERATED_BODY()
public:
    AAlpinePass();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    static AAlpinePass* Find(const UWorld* World);
    void Configure(const AlpinePassArt::FStart& Start);

    // Server: add a spell to the ledger. False with a reason when refused (and counted).
    bool AddSpell(const alpine::Event& Spell, FString& Why);
    void CountRefusal() { ++Refusals; }

    bool IsBuilt() const { return Built.Pass != nullptr; }
    const alpine::Pass* GetPass() const { return Built.Pass.get(); }
    alpine::Ledger CurrentLedger() const;
    uint64 BuiltLedger() const { return Built.LedgerDigest; }
    uint64 LocalDigest() const { return Local; }
    uint64 AuthorityDigest() const { return ServerDigest; }
    uint64 AuthorityLedger() const { return ServerLedger; }
    double AuthorityResidual() const { return ServerResidual; }
    int32 RefusalCount() const { return Refusals; }
    int32 SpellCount() const { return Spells.Num(); }
    int32 ExposedCrevasses() const;
    // The pass is built from the server's current ledger and agrees with the server's digest.
    bool MatchesAuthority() const
    {
        return IsBuilt() && ServerLedger != 0 && Built.LedgerDigest == ServerLedger && ServerDigestLedger == ServerLedger && Local == ServerDigest;
    }
    // What the pass says under a world position, or false off the pass.
    bool SpotAt(const FVector& At, alpine::Spot& Out) const;
    FString Readout(const FVector& At) const;

private:
    void StartBuild();
    void Apply(FAlpineBuilt&& Result);
    void ClearPieces();
    UProceduralMeshComponent* NewMesh(const FString& Name, bool bCollides);
    void AddBox(const FString& Name, const FTransform& Where, const FVector& Extent);

    UPROPERTY(Replicated)
    int32 Seed = 0;
    UPROPERTY(Replicated)
    int32 Depth = 0;
    UPROPERTY(Replicated)
    int32 Step = 0;
    UPROPERTY(Replicated)
    int32 History = 0;
    UPROPERTY(Replicated)
    int32 LowCell = -1;
    UPROPERTY(Replicated)
    int32 HighCell = -1;
    UPROPERTY(Replicated)
    TArray<FAlpineSpellRep> Spells;
    UPROPERTY(Replicated)
    uint64 ServerLedger = 0;
    UPROPERTY(Replicated)
    uint64 ServerDigest = 0;
    UPROPERTY(Replicated)
    uint64 ServerDigestLedger = 0;
    UPROPERTY(Replicated)
    double ServerResidual = 0;
    UPROPERTY(Replicated)
    int32 Refusals = 0;

    FAlpineBuilt Built;
    uint64 Local = 0;
    std::shared_ptr<const alpine::Transect> Transect; // Kept between rebuilds: the history never changes.
    struct FPending
    {
        uint64 Ledger = 0;
        UE::Tasks::TTask<FAlpineBuilt> Task;
    };
    TOptional<FPending> Pending;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UActorComponent>> Pieces;
    FString SiteError;
    bool bSetSnowLine = false;
};

// A rider's way to ask the server for a spell (console: Alpine.Spell thaw|advance STEPS DELTA).
UCLASS()
class HORSEGAME_API UAlpinePassRider : public UActorComponent
{
    GENERATED_BODY()
public:
    UAlpinePassRider();
    void RequestSpell(uint8 Kind, int32 Steps, double Delta);
    UFUNCTION(Server, Reliable)
    void ServerSpell(uint8 Kind, int32 Steps, double Delta);
    // On the rider: the server's last answer.
    int32 Answers = 0;
    int32 Accepted = 0;
    FString LastAnswer;

private:
    UFUNCTION(Client, Reliable)
    void ClientAnswer(bool bAccepted, const FString& Reason);
    double LastSpell = -1e9; // Server only.
};

// Opt-in on every process: -PastureFeatures=AlpinePass.
UCLASS()
class UAlpinePassFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void HorseReady(AHorseRunner& Horse) override;
};
