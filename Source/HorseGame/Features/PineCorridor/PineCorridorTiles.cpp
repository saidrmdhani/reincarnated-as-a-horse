#include "Features/PineCorridor/PineCorridorTiles.h"

#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/StaticMesh.h"
#include "Features/BiomeRecipes/BiomeRecipesActor.h"
#include "Misc/App.h"

APineCorridorTiles::APineCorridorTiles()
{
    PrimaryActorTick.bCanEverTick = true;
    USceneComponent* Origin = CreateDefaultSubobject<USceneComponent>(TEXT("Origin"));
    Origin->SetMobility(EComponentMobility::Static);
    SetRootComponent(Origin);
}

void APineCorridorTiles::Request(const genfield::Field& Field, genfield::PatchId Tile)
{
    Wanted[{Tile.x, Tile.y}] = {Field, ++NextSerial};
}

void APineCorridorTiles::Retire(genfield::PatchId Tile)
{
    const FKey Key{Tile.x, Tile.y};
    Wanted.erase(Key); // An outstanding worker's serial can no longer match.
    Clear(Key);
}

void APineCorridorTiles::Clear(FKey Key)
{
    const auto Found = TileComponents.find(Key);
    if (Found == TileComponents.end())
        return;
    for (const TWeakObjectPtr<UActorComponent>& Weak : Found->second)
        if (UActorComponent* Component = Weak.Get())
        {
            Components.Remove(Component);
            Component->Rename(nullptr, nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
            Component->DestroyComponent();
        }
    TileComponents.erase(Found);
}

void APineCorridorTiles::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    for (size_t I = 0; I < Jobs.size();)
    {
        FJob& Job = Jobs[I];
        if (!Job.Task.IsCompleted()) { ++I; continue; }
        const auto Found = Wanted.find(Job.Key);
        if (Found != Wanted.end() && Found->second.Serial == Job.Serial)
        {
            const biome::PatchPlan Plan = Job.Task.GetResult();
            if (Plan.ok())
                Apply(Job.Key, Plan);
            else
                UE_LOG(LogTemp, Error, TEXT("Pine corridor tile: %s"), UTF8_TO_TCHAR(Plan.error.c_str()));
            Wanted.erase(Found);
        }
        Jobs.erase(Jobs.begin() + I);
    }
    // At most two worker tasks, including obsolete jobs which must finish before their slot is reused.
    for (const auto& [Key, Request] : Wanted)
    {
        if (Jobs.size() >= 2) break;
        bool Running = false;
        for (const FJob& Job : Jobs)
            Running |= Job.Key == Key && Job.Serial == Request.Serial;
        if (Running) continue;
        const genfield::Field Field = Request.Field;
        const biome::Recipe Copy = Recipe;
        const genfield::PatchId Tile{Key.first, Key.second};
        Jobs.push_back({Key, Request.Serial, UE::Tasks::Launch(UE_SOURCE_LOCATION,
            [Field, Copy, Tile] { return corridor::planTile(Field, Copy, Tile); }, UE::Tasks::ETaskPriority::BackgroundNormal)});
    }
}

void APineCorridorTiles::Apply(FKey Key, const biome::PatchPlan& Plan)
{
    Clear(Key);
    auto Track = [&](UActorComponent* Component) {
        AddInstanceComponent(Component);
        Components.Add(Component);
        TileComponents[Key].Add(Component);
    };
    for (const biome::Solid& Solid : Plan.solids)
    {
        const biome::Body& B = Solid.body;
        const FName Name(*FString::Printf(TEXT("CorridorSolid_%016llx"), (unsigned long long)Solid.id));
        UShapeComponent* Shape = nullptr;
        if (B.kind == biome::Body::Sphere) { auto* S = NewObject<USphereComponent>(this, Name); S->InitSphereRadius(float(B.ex)); Shape = S; }
        else if (B.kind == biome::Body::Box) { auto* S = NewObject<UBoxComponent>(this, Name); S->InitBoxExtent(FVector(B.ex, B.ey, B.ez)); Shape = S; }
        else { auto* S = NewObject<UCapsuleComponent>(this, Name); S->InitCapsuleSize(float(B.ex), float(B.ez)); Shape = S; }
        Shape->SetMobility(EComponentMobility::Static);
        Shape->SetupAttachment(GetRootComponent());
        Shape->SetRelativeLocationAndRotation(FVector(B.x, B.y, B.z), FRotator(0, B.yaw, 0));
        Shape->SetCollisionProfileName(TEXT("BlockAll"));
        Shape->SetGenerateOverlapEvents(false);
        Shape->CanCharacterStepUpOn = ECB_No;
        if (Solid.layer != biome::Rocks) Shape->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
        Shape->SetHiddenInGame(true);
        Track(Shape);
        Shape->RegisterComponent();
    }
    if (GetNetMode() == NM_DedicatedServer || !FApp::CanEverRender()) return;
    for (const biome::Batch& Batch : Plan.batches)
    {
        UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *BiomeRecipesArt::MeshPath(Batch), nullptr, LOAD_NoWarn | LOAD_Quiet);
        if (!Mesh) continue;
        auto* Instances = NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
        Instances->SetupAttachment(GetRootComponent());
        Instances->SetStaticMesh(Mesh);
        Instances->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        const bool Tall = Batch.layer == biome::Trees || Batch.layer == biome::Rocks || Batch.layer == biome::Deadwood;
        const float Cull = Batch.layer == biome::Trees ? ABiomeRecipes::TreeCull : Batch.layer == biome::Understory ? ABiomeRecipes::UnderstoryCull : ABiomeRecipes::GroundCull;
        Instances->SetCullDistances(int32(Cull * 0.8f), int32(Cull));
        Instances->SetCastShadow(Tall);
        Instances->bAffectDistanceFieldLighting = false;
        Instances->WorldPositionOffsetDisableDistance = int32(ABiomeRecipes::WindEnd);
        Track(Instances);
        Instances->RegisterComponent();
        TArray<FTransform> Transforms;
        for (const biome::Placed& P : Batch.items)
            Transforms.Emplace(FRotator(0, P.yaw, 0), FVector(P.x, P.y, P.z - (Batch.source == biome::Source::Meadow ? 1 : 0)), FVector(P.scale[0], P.scale[1], P.scale[2]));
        Instances->AddInstances(Transforms, false, true);
    }
}
