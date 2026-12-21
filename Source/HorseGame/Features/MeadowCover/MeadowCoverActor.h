#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Features/MeadowCover/MeadowCover.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "MeadowCoverActor.generated.h"

class AGenerationField;
class UHierarchicalInstancedStaticMeshComponent;
class UMaterialParameterCollection;
class UMaterialParameterCollectionInstance;
class UStaticMesh;

namespace MeadowCoverArt
{
// The asset path the adapter draws a clump with, for a preset. Private to this slice.
HORSEGAME_API FString MeshPath(meadow::Clump Clump, bool bDry);
// -MeadowPreset=Lush|Dry and -MeadowFlowers=0. Cosmetic, so each client reads its own.
HORSEGAME_API meadow::Preset FromCommandLine(const TCHAR* CommandLine);

// The end of a horse's wake: trails the feet by up to MaxWake and catches up about a second after
// the horse stops, so trampled grass springs back behind it. Pure, for tests.
HORSEGAME_API FVector Wake(const FVector& Lag, const FVector& Feet, float DeltaSeconds);
constexpr float MaxWake = 420;

// Writes the four horses nearest the camera into Pine Valley's Weather collection: Hoof0-3 at their
// feet and Trail0-3 at the end of each wake. Breeze parts the grass between the two. Every rendering
// peer derives this from the horses it already sees, so nothing replicates.
struct HORSEGAME_API FHoofWakes
{
    void Write(UWorld& World, UMaterialParameterCollectionInstance& Params, float DeltaSeconds);

private:
    TMap<TWeakObjectPtr<const AActor>, FVector> Lag;
};
} // namespace MeadowCoverArt

// Grass and wildflowers on every patch of the generation field, drawn as one instanced batch per
// clump on each rendering peer. No collision, no per-blade actors and nothing replicated: every
// peer plans the same instances from the field's seed.
UCLASS(NotPlaceable)
class AMeadowCover : public AActor
{
    GENERATED_BODY()
public:
    AMeadowCover();
    virtual void Tick(float DeltaSeconds) override;

    // Instances per clump after the last build, for reports and tests.
    int32 Count(meadow::Clump Clump) const { return Counts[Clump]; }

    // Beyond these distances clumps fade out against the ground colour, as Pine Valley's tufts do.
    static constexpr float FadeStart = 2600, FadeEnd = 4200, WindEnd = 3000;

private:
    void Build(AGenerationField& Field);
    bool bWaiting = false;
    int32 Counts[meadow::ClumpCount] = {};

    UPROPERTY()
    TArray<TObjectPtr<UHierarchicalInstancedStaticMeshComponent>> Batches;
};

// One wind input and the four horses nearest the camera with their wakes, written to Pine Valley's
// Weather collection so the Breeze material bends grass. Pine Valley's own motion does this on PineTrail.
UCLASS()
class UMeadowWind : public UActorComponent
{
    GENERATED_BODY()
public:
    UMeadowWind();
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

    UPROPERTY()
    TObjectPtr<UMaterialParameterCollection> Weather;

private:
    MeadowCoverArt::FHoofWakes Wakes;
};

// Opt-in: -PastureFeatures=GenerationField,MeadowCover on the server and every client.
UCLASS()
class UMeadowCoverFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;
};
