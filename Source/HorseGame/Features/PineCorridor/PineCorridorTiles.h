#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Features/PineCorridor/PineCorridor.h"
#include "Tasks/Task.h"
#include <map>
#include <vector>
#include "PineCorridorTiles.generated.h"

class UActorComponent;

// Local adapter for a streamed corridor. Ground tile notifications arrive on the game thread;
// plans use copied, immutable inputs on workers and components are created only on the game thread.
UCLASS(NotPlaceable)
class HORSEGAME_API APineCorridorTiles : public AActor
{
    GENERATED_BODY()
public:
    APineCorridorTiles();
    virtual void Tick(float DeltaSeconds) override;
    void Configure(const biome::Recipe& InRecipe) { Recipe = InRecipe; }
    void Request(const genfield::Field& Field, genfield::PatchId Tile);
    void Retire(genfield::PatchId Tile);

private:
    using FKey = std::pair<int64_t, int64_t>;
    struct FRequest { genfield::Field Field; uint64 Serial = 0; };
    struct FJob { FKey Key; uint64 Serial; UE::Tasks::TTask<biome::PatchPlan> Task; };
    void Clear(FKey Key);
    void Apply(FKey Key, const biome::PatchPlan& Plan);
    biome::Recipe Recipe;
    uint64 NextSerial = 0;
    std::map<FKey, FRequest> Wanted;
    std::vector<FJob> Jobs;
    std::map<FKey, TArray<TWeakObjectPtr<UActorComponent>>> TileComponents;
    UPROPERTY() TArray<TObjectPtr<UActorComponent>> Components;
};
