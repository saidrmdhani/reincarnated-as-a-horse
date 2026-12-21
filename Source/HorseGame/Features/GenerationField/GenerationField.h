#pragma once

#include "CoreMinimal.h"
#include "Features/GenerationField/Field.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "GenerationField.generated.h"

class UMaterialInterface;
class UProceduralMeshComponent;

// The Unreal side of the generation field. Field.h owns the numbers; this file only turns them into
// a rideable surface. See Tools/GenerationField/README.md for units, axes and commands.
namespace GenerationFieldMesh
{
// One mesh section per patch: the field's flat-shaded triangles in world space, with Pine Valley
// Paint colours (alpha 0, so nothing glows). Collision is cooked from the same arrays.
HORSEGAME_API void ToSection(const genfield::Surface& Surface, TArray<FVector>& Vertices, TArray<int32>& Triangles,
                             TArray<FVector>& Normals, TArray<FColor>& Colours);
// The Paint material's extra channels (Tools/Weather/shading.py): UV0 metres, UV1 (family / 16,
// shelter 0), UV2 (drainage, baked contact darkness).
HORSEGAME_API void ToPaintUVs(const genfield::Surface& Surface, TArray<FVector2D>& UV0, TArray<FVector2D>& UV1,
                              TArray<FVector2D>& UV2);
// Contact shade footprints for everything standing on the field in this world: rocks, trunks, posts
// and buildings. Small cover such as grass, things that move and anything floating are skipped.
HORSEGAME_API std::vector<genfield::Occluder> GatherOccluders(const UWorld& World, const genfield::Field& Field);

// -FieldSeed=73 -FieldPreset=Hill|Flat -FieldPatches=2x1, read by the server.
HORSEGAME_API genfield::Field FromCommandLine(const TCHAR* CommandLine);

// Every Layout value except the patch counts, in a fixed order, so a caller's own layout replicates.
// An empty array stands for the default layout.
HORSEGAME_API TArray<double> PackLayout(const genfield::Layout& Layout);
HORSEGAME_API bool UnpackLayout(const TArray<double>& Values, genfield::Layout& Layout);
} // namespace GenerationFieldMesh

// The seeded test field: two adjoining 10 × 10 m patches 10 m ahead of the arena starts, with a low
// hill in the second, a pale path across the join and a marked keep-out area. The server spawns it
// and replicates only the seed, preset and patch count. Every peer builds identical ground and
// collision from them, so a late joiner gets the same surface without streaming geometry.
UCLASS()
class HORSEGAME_API AGenerationField : public AActor
{
    GENERATED_BODY()
public:
    AGenerationField();
    virtual void BeginPlay() override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    // The field in this world, or null. Other layers read it here instead of editing a map.
    static AGenerationField* Find(const UWorld* World);

    // Server only, before BeginPlay. The seed, preset, patch counts and any non-default layout
    // replicate, so a caller such as MeadowReview can place its own field.
    void Configure(const genfield::Field& Definition);

    bool IsBuilt() const { return bBuilt; }
    const genfield::Field& Definition() const { return Field; }
    genfield::Sample SampleAt(const FVector& World) const { return genfield::sample(Field, World.X, World.Y); }
    // Z of the built triangles under a world position: where a hoof or a marker stands.
    double SurfaceZ(const FVector& World) const { return genfield::surfaceHeight(Field, World.X, World.Y); }
    uint64 Checksum() const { return BuiltChecksum; }

    // Runs on this peer once the ground and its collision exist, or at once if they already do.
    void WhenBuilt(TFunction<void(AGenerationField&)> Callback);

    // Builds again if the ground source (see UGenerationFieldFeature::SetSource) has become ready
    // or changed. Nothing happens when the result would be the same field.
    void Refresh()
    {
        if (HasActorBegunPlay())
            Rebuild();
    }

private:
    UPROPERTY(ReplicatedUsing = OnRep_Definition)
    uint32 Seed = 73;

    UPROPERTY(ReplicatedUsing = OnRep_Definition)
    uint8 Preset = uint8(genfield::Preset::Hill);

    UPROPERTY(ReplicatedUsing = OnRep_Definition)
    FIntPoint Patches = FIntPoint(2, 1);

    // GenerationFieldMesh::PackLayout of a caller's layout, or empty for the default.
    UPROPERTY(ReplicatedUsing = OnRep_Definition)
    TArray<double> Layout;

    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Ground;

    UFUNCTION()
    void OnRep_Definition();

    void Rebuild();
    // Repaints the built sections with contact shade around whatever stands on them now. Cover
    // slices place their instances once the field is built, so this runs shortly after.
    void BakeContact(int32 Pass);

    genfield::Field Field;
    bool bBuilt = false;
    uint64 BuiltChecksum = 0;
    int32 BakedOccluders = -1;
    TArray<TFunction<void(AGenerationField&)>> Waiting;
};

// Fills in the field from its replicated seed, preset and patches, for example with another
// ground. Returns false while it is not ready; the field then waits for AGenerationField::Refresh.
using FGenerationFieldSource = TFunction<bool(genfield::Field& Next)>;

// Opt-in: -PastureFeatures=GenerationField on the server and every client.
UCLASS()
class HORSEGAME_API UGenerationFieldFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;

    // Lets one other slice supply the ground, such as PlanetGround. Call it from that slice's
    // Initialize, after Collection.InitializeDependency<UGenerationFieldFeature>(), so the source
    // is in place on every peer before the field builds.
    void SetSource(FGenerationFieldSource InSource) { Source = MoveTemp(InSource); }
    // The source in place, so a slice can wrap it (StreamFord carves into PlanetGround's ground).
    // Take it in Initialize after initializing the wrapped slice, then SetSource with the wrapper.
    const FGenerationFieldSource& GetSource() const { return Source; }
    // True when the field may build: there is no source, or it filled in Next.
    bool ApplySource(genfield::Field& Next) const { return !Source || Source(Next); }

private:
    FGenerationFieldSource Source;
};
