#include "Features/PineValley/ValleyMotion.h"
#include "Features/PineValley/HoofSpray.h"
#include "Features/PineValley/ValleyCrossing.h"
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
    const float Metres = X / 100.f;
    return Metres < 4 ? 0 : -600.f * FMath::Square(FMath::Sin((Metres - 4) * 0.095f));
}

bool InStream(const FVector& Location)
{
    return Location.X > -700 && Location.X < -100;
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
    return FMath::Abs(Hoof.Y - TrailY(Hoof.X)) < 230 || OnCrossingTrail(FVector2D(Hoof), 195)
        ? Weather::ESurface::Trail : Weather::ESurface::Grass;
}

TArray<FTransform> MeadowTufts()
{
    const FVector2D Buildings[] = {{1700, 500}, {3000, -1300}, {-3600, -600}, {2200, -60}};
    FRandomStream Random(461);
    TArray<FTransform> Tufts;
    auto Place = [&](float X, float Y) {
        if (FMath::Abs(Y - TrailY(X)) < 250 || (X > -760 && X < -40) ||
            OnCrossingTrail({X, Y}, 235))
            return;
        for (const FVector2D& B : Buildings)
            if (FVector2D::DistSquared(B, {X, Y}) < FMath::Square(450))
                return;
        const float Scale = Random.FRandRange(0.7f, 1.45f);
        Tufts.Emplace(FRotator(0, Random.FRandRange(0, 360), 0), FVector(X, Y, -2), FVector(Scale));
    };
    // Dense along the trail where riders look, sparse across the rest of the valley floor.
    for (int32 I = 0; I < 26000; ++I)
    {
        const float X = Random.FRandRange(-6000, 5500);
        const float Side = Random.FRand() < .5f ? -1 : 1;
        Place(X, TrailY(X) + Side * Random.FRandRange(250, 1600));
    }
    for (int32 I = 0; I < 6000; ++I)
        Place(Random.FRandRange(-6500, 5800), Random.FRandRange(-6000, 6000));
    // Dense shoulders collect sunlight around the ford. Leave the ramps and near wheel tracks clear.
    for (int32 I = 0; I < 2500; ++I)
        Place(Random.FRandRange(-2100, 1250), Random.FRandRange(750, 3450));
    return Tufts;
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
    for (const TCHAR* Name : {TEXT("Droplet"), TEXT("Puff"), TEXT("Ring")})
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
    if (Tuft)
    {
        auto* Grass = NewObject<UHierarchicalInstancedStaticMeshComponent>(Meadow, TEXT("Meadow"));
        Grass->SetMobility(EComponentMobility::Static);
        Grass->SetStaticMesh(Tuft);
        Grass->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Grass->SetCastShadow(false);
        Grass->bAffectDistanceFieldLighting = false;
        Grass->SetCullDistances(2600, 4200);
        Grass->WorldPositionOffsetDisableDistance = 3000;
        Meadow->SetRootComponent(Grass);
        Grass->RegisterComponent();
        Grass->AddInstances(PineValley::MeadowTufts(), false);
    }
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
        Sky->SetActorRotation(FRotator(0, Time * 0.85, 0));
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

    // The four horses nearest the view part the grass around them.
    FVector View = FVector::ZeroVector;
    if (const auto* PC = GetWorld()->GetFirstPlayerController(); PC && PC->PlayerCameraManager)
        View = PC->PlayerCameraManager->GetCameraLocation();
    TArray<FVector4, TInlineAllocator<16>> Hooves;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
    {
        const FVector Feet = It->GetActorLocation() - FVector(0, 0, It->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
        Hooves.Emplace(Feet.X, Feet.Y, Feet.Z, FVector::DistSquared(Feet, View));
    }
    Hooves.Sort([](const FVector4& A, const FVector4& B) { return A.W < B.W; });
    for (int32 I = 0; I < 4; ++I)
    {
        const FLinearColor Value = I < Hooves.Num() ? FLinearColor(Hooves[I].X, Hooves[I].Y, Hooves[I].Z, 1)
                                                    : FLinearColor(0, 0, -100000, 0);
        Params->SetVectorParameterValue(*FString::Printf(TEXT("Hoof%d"), I), Value);
    }
}
