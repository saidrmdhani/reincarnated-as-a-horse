#include "Features/ConnectedCaves/ConnectedCavesAccess.h"

#include "Engine/World.h"
#include "Features/PlanetGround/PlanetGroundActor.h"
#include "Features/Strata/StrataActor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Pasture.h"
#include "PhysicsEngine/BodySetup.h"
#include "ProceduralMeshComponent.h"
#include "TimerManager.h"

namespace
{
void Section(const std::vector<connectedcaves::CaveTriangle>& Input, const FColor& Colour,
             TArray<FVector>& Vertices, TArray<int32>& Triangles, TArray<FVector>& Normals, TArray<FColor>& Colours)
{
    for (const auto& T : Input)
    {
        const FVector A(T.a.x, T.a.y, T.a.z), B(T.b.x, T.b.y, T.b.z), C(T.c.x, T.c.y, T.c.z);
        const FVector N = FVector::CrossProduct(B - A, C - A).GetSafeNormal();
        for (const FVector& P : {A, B, C})
        {
            Triangles.Add(Vertices.Num());
            Vertices.Add(P);
            Normals.Add(N);
            Colours.Add(Colour);
        }
    }
}
}

AConnectedCavesAccess::AConnectedCavesAccess()
{
    PrimaryActorTick.bCanEverTick = false;
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
    Rock = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("CaveRock"));
    Rock->SetupAttachment(RootComponent);
    Rock->bUseAsyncCooking = false;
    Rock->bUseComplexAsSimpleCollision = true;
    Rock->SetCollisionProfileName(TEXT("BlockAll"));
    Water = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("CaveWater"));
    Water->SetupAttachment(RootComponent);
    Water->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void AConnectedCavesAccess::Build(const connectedcaves::CaveReconstruction& Cave)
{
    Rock->ClearAllMeshSections();
    Water->ClearAllMeshSections();
    if (!Cave.ok())
        return;
    TArray<FVector> V, N;
    TArray<int32> T;
    TArray<FColor> C;
    Section(Cave.ceiling, FColor(110, 102, 88), V, T, N, C);
    Section(Cave.barriers, FColor(110, 102, 88), V, T, N, C);
    if (UBodySetup* Body = Rock->GetBodySetup())
        Body->bDoubleSidedGeometry = true;
    Rock->CreateMeshSection(0, V, T, N, TArray<FVector2D>(), C, TArray<FProcMeshTangent>(), true);
    UMaterialInterface* Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Features/PineValley/Paint.Paint"));
    if (Paint)
        Rock->SetMaterial(0, Paint);
    V.Reset(); T.Reset(); N.Reset(); C.Reset();
    Section(Cave.water, FColor(55, 94, 100), V, T, N, C);
    if (V.Num())
    {
        Water->CreateMeshSection(0, V, T, N, TArray<FVector2D>(), C, TArray<FProcMeshTangent>(), false);
        if (Paint)
            Water->SetMaterial(0, Paint);
    }
}

void UConnectedCavesAccessFeature::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    FString List;
    FParse::Value(FCommandLine::Get(), TEXT("PastureFeatures="), List, false);
    if (!IsListed(List, TEXT("PlanetGround")) || !IsListed(List, TEXT("GenerationField")))
    {
        UE_LOG(LogTemp, Warning, TEXT("ConnectedCavesAccess requires GenerationField and PlanetGround"));
        return;
    }
    Collection.InitializeDependency<UPlanetGroundFeature>();
    if (IsListed(List, TEXT("Strata")))
        Collection.InitializeDependency<UStrataFeature>();
    if (auto* Field = Collection.InitializeDependency<UGenerationFieldFeature>())
    {
        Previous = Field->GetSource();
        bOwnsSource = true;
        Field->SetSource([this](genfield::Field& Next) { return Fill(Next); });
    }
}

void UConnectedCavesAccessFeature::Deinitialize()
{
    if (bOwnsSource)
        if (auto* Field = GetWorld() ? GetWorld()->GetSubsystem<UGenerationFieldFeature>() : nullptr)
            Field->SetSource(Previous);
    if (Access)
        Access->Destroy();
    Built.reset();
    Super::Deinitialize();
}

bool UConnectedCavesAccessFeature::Fill(genfield::Field& Next)
{
    if (Previous && !Previous(Next))
        return false;
    UWorld* World = GetWorld();
    const auto* Planet = World ? World->GetSubsystem<UPlanetGroundFeature>() : nullptr;
    if (!World || APastureState::UsesBuiltInArena(World->GetMapName()) || !Planet || !Planet->IsReady() || !Next.ground)
    {
        UE_LOG(LogTemp, Display, TEXT("ConnectedCavesAccess refused: needs a planet field in a level without the built-in arena floor"));
        Built.reset();
        if (Access)
            Access->Destroy(), Access = nullptr;
        return true;
    }
    const auto& Snap = Planet->GetSnapshot();
    const auto& L = Next.layout;
    const auto Packed = GenerationFieldMesh::PackLayout(L);
    const FIntPoint Patches(L.patchesX, L.patchesY);
    const uint64 Digest = planetground::digest(Snap);
    if (!Built || BuiltOn != Next.ground || SnapshotDigest != Digest || BuiltLayout != Packed || BuiltPatches != Patches)
    {
        Built.reset();
        const auto Placed = planetground::place(Snap, Planet->GetAnchor(), {}, L.patchesX, L.patchesY);
        if (!Placed.ok())
        {
            if (Access)
                Access->Destroy(), Access = nullptr;
            return true;
        }
        const auto Arena = planetground::toArena(Placed.field, L);
        const auto& Frame = static_cast<const planetground::ArenaGround&>(*Arena.ground);
        const double S = planetground::cmPerFaceUnit({});
        const int Face = Planet->GetAnchor().face;
        auto Read = [&](double X, double Y, double Depth) {
            return connectedcaves::sample(*Snap.world, planet::cube(Face, Frame.planetX(X) / S, Frame.planetY(Y) / S), Depth);
        };
        auto Height = [&](double X, double Y) { return Next.ground->height(X, Y); };
        connectedcaves::CaveLayout Design;
        Design.x0 = L.originX + 500;
        Design.x1 = L.originX + L.patchSize * L.patchesX - 500;
        Design.y = L.originY + L.patchSize * L.patchesY / 2;
        auto Cave = connectedcaves::reconstruct(Design, L.originX, L.originX + L.patchSize * L.patchesX,
                                               L.originY, L.originY + L.patchSize * L.patchesY, Height, Read);
        if (!Cave.ok())
        {
            UE_LOG(LogTemp, Display, TEXT("ConnectedCavesAccess refused: %s"), UTF8_TO_TCHAR(Cave.error.c_str()));
            if (Access)
                Access->Destroy(), Access = nullptr;
            return true;
        }
        BuiltOn = Next.ground;
        SnapshotDigest = Digest;
        BuiltLayout = Packed;
        BuiltPatches = Patches;
        Built = std::make_shared<connectedcaves::ReconstructedGround>(Next.ground, std::move(Cave));
    }
    Next.ground = Built;
    if (!bInstallQueued)
    {
        bInstallQueued = true;
        const TWeakObjectPtr<UConnectedCavesAccessFeature> Weak(this);
        World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([Weak] {
            if (Weak.IsValid())
                Weak->InstallRoof();
        }));
    }
    return true;
}

void UConnectedCavesAccessFeature::InstallRoof()
{
    bInstallQueued = false;
    UWorld* World = GetWorld();
    const AGenerationField* Field = World ? AGenerationField::Find(World) : nullptr;
    if (!Field || !Field->IsBuilt() || !Built || Field->Definition().ground != Built)
        return;
    if (!Access)
        Access = World->SpawnActor<AConnectedCavesAccess>();
    if (Access)
        Access->Build(Built->cave());
}
