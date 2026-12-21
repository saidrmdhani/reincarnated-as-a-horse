#pragma once

#include "CoreMinimal.h"
#include "Features/StreamBanks/StreamBanks.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "StreamBanksActor.generated.h"

class AGenerationField;
class UInstancedStaticMeshComponent;
class UShapeComponent;
class UStreamFordFeature;

namespace StreamBanksArt
{
// -BankPebbles=0 turns the decorative pebbles off. Read by the server and replicated once.
HORSEGAME_API bool PebblesFromCommandLine(const TCHAR* CommandLine);
// The planner's input on this peer: the built field (its ground is the stream's) and the stream.
HORSEGAME_API stream::Built BuiltFrom(const AGenerationField& Field, const stream::Ground& Stream);
// A digest of the bank's solid stones, to the millimetre, for comparing peers.
HORSEGAME_API uint64 SolidDigest(const banks::BankStones& Stones);
} // namespace StreamBanksArt

USTRUCT()
struct FStreamBankTile
{
    GENERATED_BODY()
    UPROPERTY(Transient)
    TArray<TObjectPtr<UShapeComponent>> Solids;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UInstancedStaticMeshComponent>> Batches;
};

// The stream's bank stones. The server spawns it and replicates only the pebble switch, once. Every
// peer, the dedicated server included, plans the same stones from the field and the stream once both
// are built, and builds the solid ones as named, net-addressable static shapes. Rendering peers also
// draw every stone with RockCover's meshes. The server then spawns BiomeRecipes' actor with the
// bank's cover preset and every clearance, so trees, deadwood and grass keep off the ford, the
// landings, the spawns and the bank solids. Enable StreamBanks instead of BiomeRecipes, not with it.
UCLASS(NotPlaceable)
class HORSEGAME_API AStreamBanks : public AActor
{
    GENERATED_BODY()
public:
    AStreamBanks();
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    static AStreamBanks* Find(const UWorld* World);
    // Server only, before FinishSpawning.
    void Configure(bool bInPebbles) { bPebbles = bInPebbles; }

    bool IsBuilt() const { return bBuilt; }
    uint64 LocalDigest() const { return Digest; }
    uint64 ServerSolidDigest() const { return ServerDigest; }
    bool HasLandmark() const { return bHasLandmark; }
    FVector LandmarkLocation() const { return Landmark; }
    float LandmarkRadius() const { return LandmarkReach; }

    // Create one local, non-replicated actor per peer. Built.field must have the same layout
    // and composed ground as the streamer. Planning finishes during this call.
    static AStreamBanks* CreateStreamed(UWorld& World, const stream::Built& Built, const banks::Preset& Preset);
    void ApplyStreamedTile(genfield::PatchId Patch);
    void RetireStreamedTile(genfield::PatchId Patch);
    const banks::BankStones& StreamedStones() const { return StreamedPlan; }

private:
    void Build(const AGenerationField& Field, const stream::Ground& Stream);
    void SpawnCover(const stream::Built& Built, const banks::Preset& Preset, const banks::BankStones& Stones);

    UPROPERTY(Replicated)
    bool bPebbles = true;
    UPROPERTY(Replicated)
    uint64 ServerDigest = 0;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UShapeComponent>> Solids;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UInstancedStaticMeshComponent>> Batches;

    UPROPERTY(Transient)
    TMap<FIntPoint, FStreamBankTile> StreamedTiles;

    banks::BankStones StreamedPlan;
    bool bStreamed = false;

    bool bBuilt = false;
    bool bHasLandmark = false;
    uint64 Digest = 0;
    FVector Landmark = FVector::ZeroVector;
    float LandmarkReach = 0;
};

// Opt-in: -PastureFeatures=GenerationField,StreamFord,StreamBanks with -FieldPatches=3x2 or larger.
UCLASS()
class UStreamBanksFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void OnWorldBeginPlay(UWorld& World) override;
};
