#pragma once

#include "CoreMinimal.h"
#include "Features/BiomeRecipes/BiomeRecipes.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "Tasks/Task.h"

#include <vector>
#include "BiomeRecipesActor.generated.h"

class AGenerationField;
class UHierarchicalInstancedStaticMeshComponent;
class UShapeComponent;
class UStaticMesh;

namespace BiomeRecipesArt
{
// 0 AlpineMeadow, 1 PineForest, 2 DryGrassland. NoPreset marks "no blend".
inline constexpr uint8 NoPreset = 255;
HORSEGAME_API biome::Preset PresetByIndex(uint8 Index);
// Another slice's own preset at Index 3-254, such as PineCorridor's. Every peer must register the
// same presets before the biome plans: do it from the slice's feature Initialize. An unregistered
// index falls back to AlpineMeadow, as an unknown name does.
HORSEGAME_API void RegisterPreset(uint8 Index, const biome::Preset& Preset);
HORSEGAME_API uint8 PresetIndex(const FString& Name);
// The asset a batch draws with: the owning slice's mesh path for that kind and variant.
HORSEGAME_API FString MeshPath(const biome::Batch& Batch);

// What the server reads from its command line and replicates once.
struct FDefinition
{
    uint8 From = 0;
    uint8 To = NoPreset;
    float BlendFrom = 300, BlendTo = 1700; // Field-local U, cm.
    bool bVista = true;
};
// -BiomePreset=AlpineMeadow|PineForest|DryGrassland, -BiomeBlendTo=<preset>, -BiomeBlend=300:1700
// and -BiomeVista=0 to drop the authored sightline.
HORSEGAME_API FDefinition FromCommandLine(const TCHAR* CommandLine);
HORSEGAME_API biome::Recipe ToRecipe(const FDefinition& Definition);

// A caller's authored overrides as eight values each (u0, v0, u1, v1, halfWidth, then solids,
// understory and ground cover as 0 or 1), so they replicate with the definition.
HORSEGAME_API TArray<double> PackOverrides(const std::vector<biome::Override>& Overrides);
HORSEGAME_API bool UnpackOverrides(const TArray<double>& Values, std::vector<biome::Override>& Overrides);
} // namespace BiomeRecipesArt

// One biome on every patch of the generation field: grass, flowers, stones, trees, understory and
// deadwood from one recipe. The server spawns it and replicates only the recipe's definition.
// Every peer, the dedicated server included, plans the same solids and builds their collision;
// rendering peers also draw one instanced batch per mesh. Planning runs on a background task from
// copied inputs; components are made on the game thread. If the field rebuilds with a different
// checksum, the biome plans again and keeps its old collision until the new one is in place.
// Use it instead of MeadowCover, RockCover and WoodlandCover, not beside them.
UCLASS(NotPlaceable)
class HORSEGAME_API ABiomeRecipes : public AActor
{
    GENERATED_BODY()
public:
    ABiomeRecipes();
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    static ABiomeRecipes* Find(const UWorld* World);
    void Configure(const BiomeRecipesArt::FDefinition& Definition);
    // Server only, before spawning finishes: clearings a caller adds to the recipe, such as
    // MeadowReview's quiet centre and route corridor.
    void ConfigureOverrides(const std::vector<biome::Override>& Extra);
    BiomeRecipesArt::FDefinition Definition() const { return {From, To, BlendFrom, BlendTo, bVista}; }

    bool IsBuilt() const { return bBuilt; }
    // A digest of every solid's id and position. The server replicates its own for comparison.
    uint64 SolidDigest() const { return LocalDigest; }
    uint64 AuthorityDigest() const { return ServerDigest; }
    int32 SolidCount() const { return Solids.Num(); }
    int32 Count(biome::Layer Layer) const { return Counts[Layer]; }

    static constexpr float GroundCull = 4200;
    static constexpr float UnderstoryCull = 3500;
    static constexpr float TreeCull = 6000;
    static constexpr float WindEnd = 3000;

private:
    // Starts planning for the field as it is now, on a background task.
    void Plan(const AGenerationField& Field);
    // Replaces every component with the finished plans. Game thread only.
    void Apply(const std::vector<biome::PatchPlan>& Plans, const biome::Recipe& Recipe, uint64 Seed);
    void AddSolid(const biome::Solid& Solid);
    UHierarchicalInstancedStaticMeshComponent* Batch(UStaticMesh* Mesh, biome::Layer Layer, const FLinearColor* Colour);

    UPROPERTY(Replicated)
    uint8 From = 0;

    UPROPERTY(Replicated)
    uint8 To = BiomeRecipesArt::NoPreset;

    UPROPERTY(Replicated)
    float BlendFrom = 300;

    UPROPERTY(Replicated)
    float BlendTo = 1700;

    UPROPERTY(Replicated)
    bool bVista = true;

    // BiomeRecipesArt::PackOverrides of the caller's clearings.
    UPROPERTY(Replicated)
    TArray<double> ExtraOverrides;

    // Set once the server has built, so clients and late joiners can compare.
    UPROPERTY(Replicated)
    uint64 ServerDigest = 0;

    UPROPERTY()
    TArray<TObjectPtr<UShapeComponent>> Solids;

    UPROPERTY()
    TArray<TObjectPtr<UHierarchicalInstancedStaticMeshComponent>> Batches;

    int32 Counts[biome::LayerCount] = {};
    uint64 LocalDigest = 0;
    bool bWaiting = false;
    bool bBuilt = false;
    // The field checksum the current or pending plan was made for.
    uint64 PlannedFor = 0;
    // The field checksum the components in place were planned for; part of each solid's name.
    uint64 AppliedFor = 0;
    TWeakObjectPtr<AGenerationField> Ground;
    struct FPending
    {
        biome::Recipe Recipe;
        uint64 Seed = 0;
        uint64 Checksum = 0;
        UE::Tasks::TTask<std::vector<biome::PatchPlan>> Task;
    };
    TOptional<FPending> Pending;
};

// Opt-in on every process: -PastureFeatures=GenerationField,BiomeRecipes
UCLASS()
class UBiomeRecipesFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;
};
