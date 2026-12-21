#include "Features/PineValley/ValleyMotion.h"
#include "Features/PineValley/ValleyLayout.h"
#include "Features/PineValley/HoofSpray.h"
#include "Features/PineValley/ValleyGround.h"
#include "Features/Weather/HorseWeathering.h"
#include "Features/Weather/Soundscape.h"
#include "TimerManager.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/WorldSettings.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Pasture.h"
#include "UObject/ConstructorHelpers.h"

namespace PineValley
{
void InstallCollision(UWorld& World)
{
    // The mountain silhouettes don't form a continuous non-walkable rim.
    // Put the inner faces exactly at the four edges of the generated floor.
    auto Edge = [&](FVector At, FVector Extents)
    {
        auto* Box = NewObject<UBoxComponent>(World.GetWorldSettings());
        Box->SetMobility(EComponentMobility::Static);
        Box->SetWorldLocation(At);
        Box->InitBoxExtent(Extents);
        Box->SetCollisionProfileName(TEXT("BlockAll"));
        Box->SetGenerateOverlapEvents(false);
        Box->RegisterComponent();
    };
    Edge({-7150, 0, 1500}, {50, 6600, 2000});
    Edge({6350, 0, 1500}, {50, 6600, 2000});
    for (int32 Side : {-1, 1})
        Edge({-400, Side * 6550., 1500}, {6800, 50, 2000});

    // The imported batches have triangle data but no simple collision. Only
    // camera sweeps see crowns. Body sweeps also see Grove's stream boulders.
    for (TActorIterator<AStaticMeshActor> It(&World); It; ++It)
    {
        auto* Mesh = It->GetStaticMeshComponent();
        const FName Name = Mesh->GetStaticMesh() ? Mesh->GetStaticMesh()->GetFName() : NAME_None;
        if (Name != TEXT("Grove") && Name != TEXT("Foliage"))
            continue;
        Mesh->SetCollisionResponseToAllChannels(ECR_Ignore);
        Mesh->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
        if (Name == TEXT("Grove"))
            Mesh->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
        Mesh->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        if (!Mesh->IsPhysicsStateCreated())
            Mesh->RecreatePhysicsState();
    }
}

float TrailY(float X)
{
    return pinevalley::trailY(X);
}

bool InStream(const FVector& Location)
{
    return Location.X > pinevalley::kStreamFrom && Location.X < pinevalley::kStreamTo;
}

Weather::ESurface HoofSurface(const FVector& Hoof)
{
    if (InStream(Hoof))
    {
        if (Hoof.Z < -10)
            return Weather::ESurface::Water;
        if (FMath::Abs(Hoof.Y) < 290)
            return Weather::ESurface::Wood;
    }
    // The banks wander: shallow water reaches past the straight channel in places.
    if (Hoof.Z < -14 && FMath::Abs(Hoof.X + 400) < 300 + BankOut(FVector2D(Hoof)))
        return Weather::ESurface::Water;
    return FMath::Abs(Hoof.Y - TrailY(Hoof.X)) < 230 || OnCrossingTrail(FVector2D(Hoof), 195)
        ? Weather::ESurface::Trail : Weather::ESurface::Grass;
}

// Dry, open ground: off every route, out of the water and clear of the buildings.
static bool CanGrow(const FVector2D& At, double Clearance)
{
    if (At.X < -7000 || At.X > 6270 || FMath::Abs(At.Y) > 6400 || FMath::Abs(At.Y - TrailY(At.X)) < Clearance ||
        FMath::Abs(At.X + 400) < 315 + BankOut(At) || OnCrossingTrail(At, Clearance - 15))
        return false;
    for (const FPad& Pad : Pads)
        if (FVector2D::DistSquared(Pad.At, At) < FMath::Square(FMath::Min(450, Pad.Radius - 125)))
            return false;
    return true;
}

TArray<FTransform> MeadowTufts()
{
    FRandomStream Random(461);
    TArray<FTransform> Tufts;
    auto Place = [&](double X, double Y) {
        const FVector2D At(X, Y);
        if (!CanGrow(At, pinevalley::kTrailClear))
            return;
        // Grass gathers in drifts with cropped lawns between them, and thins to a short fringe beside the trail.
        const double Drift = FMath::PerlinNoise2D(At * 0.0021) + 0.5 * FMath::PerlinNoise2D(At * 0.0067);
        const bool bLawn = Random.FRand() > 0.78 + Drift;
        if (bLawn && Random.FRand() < 0.3)
            return;
        const double Away = FMath::Min(FMath::Abs(Y - TrailY(X)), RouteDistance(At));
        const double Scale = Random.FRandRange(0.75, 1.25) * (bLawn ? 0.5 : 1 + 0.45 * Drift) * FMath::Lerp(0.5, 1.12, Smooth(250, 520, Away));
        Tufts.Emplace(FRotator(0, Random.FRandRange(0, 360), 0), FVector(At, GroundHeight(At) - 2), FVector(Scale));
    };
    // Dense along the trail where riders look, sparser across the rest of the valley floor.
    for (int32 I = 0; I < 62000; ++I)
    {
        const double X = Random.FRandRange(-6600, 6000);
        const double Side = Random.FRand() < .5f ? -1 : 1;
        Place(X, TrailY(X) + Side * (250 + 1900 * FMath::Pow(Random.FRand(), 1.35f)));
    }
    for (int32 I = 0; I < 26000; ++I)
        Place(Random.FRandRange(-6900, 6200), Random.FRandRange(-6300, 6300));
    // Dense shoulders collect sunlight around the ford. Leave the ramps and near wheel tracks clear.
    for (int32 I = 0; I < 9000; ++I)
        Place(Random.FRandRange(-2100, 1250), Random.FRandRange(750, 3450));
    return Tufts;
}

TArray<TArray<FTransform>> MeadowFlora()
{
    TArray<TArray<FTransform>> Flora;
    Flora.SetNum(UE_ARRAY_COUNT(FloraNames));
    FRandomStream Random(873);
    auto Place = [&](int32 Plant, const FVector2D& At, double Clearance, double Low, double High) {
        if (CanGrow(At, Clearance))
            Flora[Plant].Emplace(FRotator(0, Random.FRandRange(0, 360), 0), FVector(At, GroundHeight(At) - 2),
                                 FVector(Random.FRandRange(Low, High)));
    };
    auto Scatter = [&](double Radius) {
        const double Angle = Random.FRandRange(0, 2 * UE_PI), Away = Radius * FMath::Pow(Random.FRand(), 0.7f);
        return FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Away;
    };
    // Each drift is one colour. Most follow the trail; the rest reward leaving it.
    for (int32 I = 0; I < 210; ++I)
    {
        const double X = Random.FRandRange(-6500, 6000);
        const double Side = Random.FRand() < .5f ? -1 : 1;
        const FVector2D Heart = I < 130 ? FVector2D(X, TrailY(X) + Side * Random.FRandRange(300, 1300))
                                        : FVector2D(X, Random.FRandRange(-5800, 5800));
        const int32 Plant = I % 4;
        const double Radius = Random.FRandRange(110, 380);
        for (int32 J = 0, Count = FMath::RoundToInt32(Radius / 14); J < Count; ++J)
            Place(Plant, Heart + Scatter(Radius), 262, 0.7, 1.25);
    }
    for (int32 I = 0; I < 420; ++I)
    {
        const FVector2D Heart(Random.FRandRange(-6700, 6000), Random.FRandRange(-6100, 6100));
        if (I % 2)
            for (int32 J = 0; J < 6; ++J)
                Place(4, Heart + Scatter(210), 430, 0.8, 1.6);
        else
            for (int32 J = 0; J < 3; ++J)
                Place(5, Heart + Scatter(190), 560, 0.8, 1.9);
    }
    // Reeds stand in short, dense runs just above the waterline.
    for (int32 I = 0; I < 1700; ++I)
    {
        const double Y = Random.FRandRange(-6200, 6200), Side = Random.FRand() < .5f ? -1 : 1;
        if (FMath::PerlinNoise1D(Y * 0.0031 + Side * 7.3) < 0.02)
            continue;
        FVector2D At(-400 + Side * 300, Y);
        At.X += Side * (BankOut(At) + Random.FRandRange(18, 85));
        Place(6, At, 290, 0.75, 1.45);
    }
    return Flora;
}
} // namespace PineValley

UValleyMotionFeature::UValleyMotionFeature()
{
    bEnabledByDefault = true;
    static ConstructorHelpers::FObjectFinder<UMaterialParameterCollection> Collection(
        TEXT("/Game/Features/PineValley/Weather.Weather"));
    Weather = Collection.Object;
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Grass(TEXT("/Game/Features/PineValley/Tuft.Tuft"));
    Tuft = Grass.Object;
    for (const TCHAR* Name : PineValley::FloraNames)
    {
        ConstructorHelpers::FObjectFinder<UStaticMesh> Mesh(
            *FString::Printf(TEXT("/Game/Features/PineValley/%s.%s"), Name, Name));
        Flora.Add(Mesh.Object);
    }
    for (const TCHAR* Name : {TEXT("Droplet"), TEXT("Dust"), TEXT("Ring")})
    {
        ConstructorHelpers::FObjectFinder<UStaticMesh> Mesh(
            *FString::Printf(TEXT("/Game/Features/PineValley/%s.%s"), Name, Name));
        Spray.Add(Mesh.Object);
    }
}

void UValleyMotionFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (UWorld::RemovePIEPrefix(World.GetMapName()) != TEXT("PineTrail"))
        return;
    PineValley::InstallCollision(World);
    // Hooves sound and print according to what they land on: the stream, the bridge deck, the
    // worn trail or the meadow.
    Weather::SetSurfaceClassifier(&World, PineValley::HoofSurface);
    if (World.GetNetMode() == NM_DedicatedServer || !FApp::CanEverRender())
        return;

    auto* Motion = NewObject<UValleyMotion>(World.GetWorldSettings());
    Motion->Weather = Weather;
    for (TActorIterator<AStaticMeshActor> It(&World); It; ++It)
    {
        if (It->ActorHasTag(TEXT("ValleySails")))
        {
            Motion->Sails = *It;
            // The four identical blades have a symmetric bounding box about the axle.
            Motion->Hub = It->GetComponentsBoundingBox(true).GetCenter();
        }
        else if (It->ActorHasTag(TEXT("ValleyClouds")))
            Motion->Clouds = *It;
        else if (It->ActorHasTag(TEXT("ValleyCurrent")))
            Motion->Current = *It;
        else if (It->ActorHasTag(TEXT("ValleyBirds")))
            Motion->Birds = *It;
    }
    if (ensure(Motion->Sails.IsValid() && Motion->Clouds.IsValid() && Motion->Current.IsValid()))
        Motion->RegisterComponent();

    // Cosmetic and identical on every client, so nothing replicates.
    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transient;
    auto* Meadow = World.SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
    auto Plant = [Meadow](const TCHAR* Name, UStaticMesh* Mesh, const TArray<FTransform>& At, float Near, float Far) {
        if (!Mesh)
            return;
        auto* Plants = NewObject<UHierarchicalInstancedStaticMeshComponent>(Meadow, Name);
        Plants->SetMobility(EComponentMobility::Static);
        Plants->SetStaticMesh(Mesh);
        Plants->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Plants->SetCastShadow(false);
        Plants->bAffectDistanceFieldLighting = false;
        Plants->SetCullDistances(Near, Far);
        Plants->WorldPositionOffsetDisableDistance = 3000;
        if (!Meadow->GetRootComponent())
            Meadow->SetRootComponent(Plants);
        Plants->RegisterComponent();
        Plants->AddInstances(At, false);
    };
    Plant(TEXT("Meadow"), Tuft, PineValley::MeadowTufts(), 3200, 6800);
    const TArray<TArray<FTransform>> Layouts = PineValley::MeadowFlora();
    for (int32 I = 0; I < Layouts.Num(); ++I)
        Plant(PineValley::FloraNames[I], Flora[I], Layouts[I], 5000, 8500);
    // The creek murmurs under the bridge and along both reaches of the stream.
    World.GetTimerManager().SetTimerForNextTick([&World] {
        for (const float Y : {-3600.f, 0.f, 3600.f})
            USoundscape::AddWater(&World, FVector(-400, Y, -10), 2600);
    });
    if (Spray.Num() == 3 && !Spray.Contains(nullptr))
    {
        auto* Hooves = NewObject<UHoofSpray>(Meadow, TEXT("HoofSpray"));
        Hooves->Setup(Spray[0], Spray[1], Spray[2]);
        Hooves->RegisterComponent();
    }
}

UValleyMotion::UValleyMotion()
{
    PrimaryComponentTick.bCanEverTick = true;
}

void UValleyMotion::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(DeltaTime, TickType, Tick);
    const auto* State = GetWorld()->GetGameState();
    if (!State)
        return;

    // Derive poses from server time so late arrivals see the same scenery without transform traffic.
    const double Time = State->GetServerWorldTimeSeconds();
    if (auto* Rotor = Sails.Get())
    {
        const FQuat Rotation(FVector::ForwardVector, Time * UE_DOUBLE_PI / 8.);
        Rotor->SetActorLocationAndRotation(Hub - Rotation.RotateVector(Hub), Rotation);
    }
    if (auto* Sky = Clouds.Get())
        Sky->SetActorRotation(FRotator(0, Time * 0.22, 0));
    if (auto* Water = Current.Get())
        Water->SetActorLocation(FVector(0, FMath::Fmod(Time * 135., 1000.), 0));
    // The model faces each bird clockwise around the valley.
    if (auto* Flock = Birds.Get())
        Flock->SetActorRotation(FRotator(0, -Time * 5.5, 0));

    auto* Params = Weather ? GetWorld()->GetParameterCollectionInstance(Weather) : nullptr;
    if (!Params)
        return;
    // One slow gusting wind for grass, trees and leaves.
    const float Heading = 1.25f + 0.3f * FMath::Sin(Time * 0.05);
    const float Gust = 0.85f + 0.35f * FMath::Sin(Time * 0.21) + 0.2f * FMath::Sin(Time * 0.53 + 1.3);
    Params->SetVectorParameterValue(TEXT("Wind"), FLinearColor(FMath::Cos(Heading), FMath::Sin(Heading), Gust, 0));

    // The four horses nearest the view part the grass around them and along their wakes.
    Wakes.Write(*GetWorld(), *Params, DeltaTime);
}
