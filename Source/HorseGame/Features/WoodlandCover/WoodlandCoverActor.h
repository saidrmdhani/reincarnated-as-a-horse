#pragma once

#include "CoreMinimal.h"
#include "Features/WoodlandCover/WoodlandCover.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "WoodlandCoverActor.generated.h"

class AGenerationField;
class UHierarchicalInstancedStaticMeshComponent;
class UPrimitiveComponent;
class UStaticMesh;

namespace WoodlandCoverArt
{
// The asset a kind is drawn with in a tint. Private to this slice.
HORSEGAME_API FString MeshPath(woods::Kind Kind, woods::Tint Tint);
// -WoodlandPreset=Showcase|OpenPair|Grove, read by the server and replicated.
HORSEGAME_API uint8 PresetFromCommandLine(const TCHAR* CommandLine);
// -WoodlandTint=Summer|Autumn|Snow, read by the server and replicated. Visual only.
HORSEGAME_API uint8 TintFromCommandLine(const TCHAR* CommandLine);
HORSEGAME_API woods::Preset PresetByIndex(uint8 Index);
} // namespace WoodlandCoverArt

// Trees, understory and deadwood on every patch of the generation field. The server spawns one and
// replicates only the preset and tint. Every peer, the dedicated server included, then plans the
// same items: solid capsules and boxes from their footprints everywhere, and instanced meshes on
// peers that render. A late joiner builds the same trunks with the same ids.
UCLASS(NotPlaceable)
class HORSEGAME_API AWoodlandCover : public AActor
{
    GENERATED_BODY()
public:
    AWoodlandCover();
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    static AWoodlandCover* Find(const UWorld* World);
    void Configure(uint8 InPreset, uint8 InTint) { Preset = InPreset, Tint = InTint; }

    bool IsBuilt() const { return bBuilt; }
    // The landmark old firs: stable ids and base positions, the same on every peer.
    const TArray<uint64>& LandmarkIds() const { return Landmarks; }
    const TArray<FVector>& LandmarkLocations() const { return LandmarkBases; }
    int32 SolidCount() const { return Solids.Num(); }

    // Crowns stop drawing beyond the preset's detail distance; understory sooner.
    static constexpr float UnderstoryCull = 3500;
    static constexpr float WindEnd = 4000;

private:
    void Build(AGenerationField& Field);
    void AddSolid(const woods::Item& Item);
    UHierarchicalInstancedStaticMeshComponent* Batch(UStaticMesh* Mesh, float CullEnd, const FLinearColor* Colour);

    UPROPERTY(Replicated)
    uint8 Preset = 0;

    UPROPERTY(Replicated)
    uint8 Tint = 0;

    UPROPERTY()
    TArray<TObjectPtr<UPrimitiveComponent>> Solids;

    UPROPERTY()
    TArray<TObjectPtr<UHierarchicalInstancedStaticMeshComponent>> Batches;

    TArray<uint64> Landmarks;
    TArray<FVector> LandmarkBases;
    bool bWaiting = false;
    bool bBuilt = false;
};

// Opt-in: -PastureFeatures=GenerationField,WoodlandCover -FieldPatches=2x2 on every process.
UCLASS()
class UWoodlandCoverFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;
};
