#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Features/RegionalRide/DrainageScene.h"
#include "DrainageWater.generated.h"

class UProceduralMeshComponent;
class UMaterialInterface;

// Client-local water meshes have exactly the same lifetime as the streamed ground tiles.
UCLASS(NotPlaceable)
class HORSEGAME_API ADrainageWater : public AActor
{
    GENERATED_BODY()
public:
    ADrainageWater();
    void Apply(const regionalride::DrainageGround& Ground, const genfield::Field& Field, genfield::PatchId Patch);
    void Retire(genfield::PatchId Patch);
private:
    UPROPERTY() TMap<FIntPoint, TObjectPtr<UProceduralMeshComponent>> Tiles;
    UPROPERTY() TObjectPtr<UMaterialInterface> Material = nullptr;
};
