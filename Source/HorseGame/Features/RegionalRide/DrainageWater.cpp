#include "Features/RegionalRide/DrainageWater.h"
#include "Features/StreamFord/StreamFordActor.h"
#include "Materials/MaterialInterface.h"
#include "ProceduralMeshComponent.h"

ADrainageWater::ADrainageWater()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Origin")));
}

void ADrainageWater::Apply(const regionalride::DrainageGround& Ground, const genfield::Field& Field, genfield::PatchId Patch)
{
    const FIntPoint Key(int32(Patch.x), int32(Patch.y));
    if (Tiles.Contains(Key)) return;
    const auto Sheet = stream::waterSheetOf(Ground, Field.layout, genfield::patchRegion(Field, Patch.x, Patch.y));
    if (Sheet.empty()) return;
    if (!Material)
    {
        Material = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Features/PineValley/Stream.Stream"));
        if (!Material) Material = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"));
    }
    auto* Mesh = NewObject<UProceduralMeshComponent>(this);
    Mesh->SetupAttachment(GetRootComponent());
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetCastShadow(false);
    Mesh->RegisterComponent();
    TArray<FVector> Vertices, Normals;
    TArray<int32> Indices;
    TArray<FColor> Colours;
    StreamFordArt::ToSection(Sheet, Vertices, Indices, Normals, Colours);
    Mesh->CreateMeshSection(0, Vertices, Indices, Normals, TArray<FVector2D>(), Colours, TArray<FProcMeshTangent>(), false);
    if (Material) Mesh->SetMaterial(0, Material);
    Tiles.Add(Key, Mesh);
}

void ADrainageWater::Retire(genfield::PatchId Patch)
{
    const FIntPoint Key(int32(Patch.x), int32(Patch.y));
    if (TObjectPtr<UProceduralMeshComponent>* Mesh = Tiles.Find(Key))
    {
        if (*Mesh) (*Mesh)->DestroyComponent();
        Tiles.Remove(Key);
    }
}
