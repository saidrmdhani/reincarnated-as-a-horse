#pragma once

#include "CoreMinimal.h"
#include "Features/PineCorridor/PineCorridor.h"
#include "Engine/EngineTypes.h"
#include "Foundation/PastureFeature.h"
#include "PineCorridorFeature.generated.h"

namespace PineCorridorArt
{
// The BiomeRecipes preset indices this slice registers on every peer.
inline constexpr uint8 FirsIndex = 3, MixedIndex = 4;
// Spawn a single corridor with all reservations already folded into its recipe.
HORSEGAME_API void Spawn(UWorld& World, const biome::Recipe& Recipe);
} // namespace PineCorridorArt

// The pine corridor of #29 on the generation field and StreamFord's channel: a BiomeRecipes biome
// with the corridor's two presets blended across the forest gap, and StreamFord's clearances. The
// server spawns the biome actor itself; every peer registers the presets, so only the indices and
// clearances replicate. Use it instead of BiomeRecipes, MeadowCover, RockCover and WoodlandCover.
//
// Opt-in on every process: -PastureFeatures=GenerationField,StreamFord,PineCorridor -FieldPatches=3x2
// GlobeEntry uses the streamed tile adapter instead of spawning this fixture. With StreamBanks,
// the bank planner supplies the reserved corridor recipe.
UCLASS()
class UPineCorridorFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void Deinitialize() override;

private:
    void TrySpawn();
    FTimerHandle WaitForStream;
};
