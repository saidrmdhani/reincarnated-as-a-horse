#include "Features/PaddockField/PaddockMotion.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/MeadowCover/MeadowCoverActor.h"
#include "Features/PaddockField/PaddockField.h"
#include "Features/Weather/ClimateDirector.h"
#include "Features/Weather/WeatherState.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/AutomationTest.h"

void PaddockMotion::Install(UWorld& World)
{
    Weather::SetFairShade(&World, FairShade);
    AWorldSettings* Settings = World.GetWorldSettings();
    if (!Settings)
        return;
    // The meadow and woodland meshes already wear Breeze; it only needs the horses written in.
    if (auto* Collection = LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/Game/Features/PineValley/Weather.Weather"), nullptr,
                                                                    LOAD_NoWarn | LOAD_Quiet))
    {
        auto* Wind = NewObject<UMeadowWind>(Settings, TEXT("PaddockWind"));
        Wind->Weather = Collection;
        Wind->RegisterComponent();
    }
    NewObject<UPaddockDrift>(Settings, TEXT("PaddockDrift"))->RegisterComponent();
}

void PaddockMotion::FMote::Step(const FVector2D& WindDir, float WindStrength, float Dt)
{
    if (!Alive())
        return;
    Age += Dt;
    const float T = Age + Phase * 10;
    // Wind carries it toward a drift speed; a flutter swings it across the wind and bobs it.
    const float Carry = (bLeaf ? 70.f : 95.f) * (0.4f + WindStrength);
    const FVector Target(WindDir.X * Carry, WindDir.Y * Carry, bLeaf ? -55.f : -14.f);
    Velocity += (Target - Velocity) * FMath::Min(1.f, Dt * 1.5f);
    const FVector Side(-WindDir.Y, WindDir.X, 0);
    const FVector Flutter = Side * FMath::Sin(T * (bLeaf ? 2.1f : 3.3f)) * (bLeaf ? 45.f : 25.f) +
                            FVector(0, 0, FMath::Sin(T * 4.7f) * (bLeaf ? 10.f : 22.f));
    At += (Velocity + Flutter) * Dt;
    if (At.Z <= Ground + 1)
        Life = FMath::Min(Life, Age + 0.35f); // Settles, then fades.
}

float PaddockMotion::FMote::Size() const
{
    return Alive() ? FMath::Clamp(Age / 0.4f, 0.f, 1.f) * FMath::Clamp((Life - Age) / 0.6f, 0.f, 1.f) : 0.f;
}

UPaddockDrift::UPaddockDrift()
{
    PrimaryComponentTick.bCanEverTick = true;
}

void UPaddockDrift::BeginPlay()
{
    Super::BeginPlay();
    Random.Initialize(int32(FPlatformTime::Cycles()));
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"), nullptr, LOAD_NoWarn | LOAD_Quiet);
    UMaterialInterface* Base =
        LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"), nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (!Cube || !Base)
        return;
    // Cream and buttercup petals match the meadow flowers; summer green for the broadleaf leaves.
    const FLinearColor Colours[KindCount] = {{0.78f, 0.76f, 0.66f}, {0.85f, 0.62f, 0.12f}, {0.18f, 0.32f, 0.08f}};
    TArray<FTransform> Hidden;
    Hidden.Init(FTransform(FQuat::Identity, FVector::ZeroVector, FVector::ZeroVector), PerKind);
    for (int32 K = 0; K < KindCount; ++K)
    {
        auto* Batch = NewObject<UInstancedStaticMeshComponent>(GetOwner());
        Batch->SetMobility(EComponentMobility::Movable);
        Batch->SetStaticMesh(Cube);
        Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Batch->SetCastShadow(false);
        Batch->bAffectDistanceFieldLighting = false;
        Batch->SetCanEverAffectNavigation(false);
        Batch->SetCullDistances(3000, 3600);
        if (auto* Tint = UMaterialInstanceDynamic::Create(Base, this))
        {
            Tint->SetVectorParameterValue(TEXT("Color"), Colours[K]);
            Batch->SetMaterial(0, Tint);
        }
        Batch->RegisterComponent();
        Batch->AddInstances(Hidden, false, true);
        Batches[K] = Batch;
    }
}

void UPaddockDrift::Gather()
{
    Sources.Reset();
    for (TObjectIterator<UHierarchicalInstancedStaticMeshComponent> It; It; ++It)
    {
        if (It->GetWorld() != GetWorld() || !It->GetStaticMesh())
            continue;
        const FString Name = It->GetStaticMesh()->GetName();
        const bool bTree = Name.Contains(TEXT("Broadleaf"));
        const EKind Kind = bTree ? Leaf : Name.Contains(TEXT("YellowFlowers")) ? Yellow : White;
        if (!bTree && !Name.Contains(TEXT("Flowers")))
            continue;
        const int32 Count = It->GetInstanceCount();
        // A few hundred launch points are plenty; spread them over the whole batch.
        const int32 Stride = FMath::Max(1, Count / (bTree ? 120 : 300));
        for (int32 I = 0; I < Count; I += Stride)
        {
            FTransform Instance;
            if (!It->GetInstanceTransform(I, Instance, true))
                continue;
            FVector At = Instance.GetLocation();
            // Leaves leave the lower edge of the crown.
            if (bTree)
                At.Z += 380 * Instance.GetScale3D().Z;
            Sources.Add({At, Kind});
        }
    }
}

void UPaddockDrift::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    UWorld* World = GetWorld();
    if (!Batches[0] || !World)
        return;
    // The cover is planned after the generation field arrives; look until it has been placed.
    GatherIn -= DeltaTime;
    if (GatherIn <= 0 && Searched < 60)
    {
        Gather();
        Searched += 3;
        GatherIn = Sources.IsEmpty() ? 3 : 1e9f;
    }
    Weather::FNow Air;
    Weather::Now(World, Air);
    const float Strength = FMath::Clamp(Air.WindStrength, 0.f, 1.5f);

    FVector Eye = FVector::ZeroVector;
    const auto* PC = World->GetFirstPlayerController();
    if (PC && PC->PlayerCameraManager)
        Eye = PC->PlayerCameraManager->GetCameraLocation();

    // Rare launches, a little more often in a gust, only from sources in front of the rider.
    Launch += DeltaTime * Rate * (0.6f + 0.6f * Strength);
    while (Launch >= 1 && !Sources.IsEmpty())
    {
        Launch -= 1;
        for (int32 Try = 0; Try < 12; ++Try)
        {
            const FSource& Source = Sources[Random.RandHelper(Sources.Num())];
            const float Distance = FVector::Dist2D(Source.At, Eye);
            if (Distance < 300 || Distance > 2600)
                continue;
            PaddockMotion::FMote* Free = nullptr;
            for (PaddockMotion::FMote& Mote : Motes[Source.Kind])
                if (!Mote.Alive())
                {
                    Free = &Mote;
                    break;
                }
            if (!Free)
                break;
            const bool bLeaf = Source.Kind == Leaf;
            const FVector Spread(Random.FRandRange(-1, 1) * (bLeaf ? 180 : 40), Random.FRandRange(-1, 1) * (bLeaf ? 180 : 40),
                                 bLeaf ? Random.FRandRange(0, 150) : Random.FRandRange(18, 40));
            *Free = PaddockMotion::FMote();
            Free->At = Source.At + Spread;
            Free->bLeaf = bLeaf;
            Free->Phase = Random.FRand();
            Free->Life = Random.FRandRange(4.5f, 8.f);
            Free->Ground = float(UPaddockFieldFeature::GroundZ(*World, Free->At.X, Free->At.Y));
            // Petals lift off the flower head on the gust that frees them.
            Free->Velocity = FVector(Air.WindDir.X, Air.WindDir.Y, 0) * 40 + FVector(0, 0, bLeaf ? 0 : 55);
            break;
        }
    }

    const float Time = World->GetTimeSeconds();
    for (int32 K = 0; K < KindCount; ++K)
    {
        bool bAny = false;
        TArray<FTransform> Poses;
        Poses.Reserve(PerKind);
        for (PaddockMotion::FMote& Mote : Motes[K])
        {
            const bool bWas = Mote.Alive();
            Mote.Step(Air.WindDir, Strength, DeltaTime);
            bAny |= bWas;
            const float Size = Mote.Size();
            // A thin card that tumbles about its own axis. The engine cube is one metre across.
            const FVector Scale = K == Leaf ? FVector(0.07f, 0.045f, 0.006f) * Size : FVector(0.05f, 0.035f, 0.005f) * Size;
            const float Spin = Time * (K == Leaf ? 140.f : 260.f) + Mote.Phase * 360;
            Poses.Emplace(FRotator(Spin, Mote.Phase * 360 + Time * 40, Spin * 0.6f).Quaternion(), Mote.At, Scale);
        }
        if (bAny)
            // Incremental instance updates; marking the whole render state dirty would rebuild the
            // proxy every frame on the render thread.
            Batches[K]->BatchUpdateInstancesTransforms(0, Poses, true, false, true);
    }
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPaddockMoteFlight, "HorseGame.PaddockField.MoteDrift",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPaddockMoteFlight::RunTest(const FString& Parameters)
{
    PaddockMotion::FMote Petal;
    Petal.At = FVector(0, 0, 200);
    Petal.Life = 6;
    for (int32 I = 0; I < 60; ++I)
        Petal.Step(FVector2D(1, 0), 0.6f, 1 / 30.f);
    TestTrue(TEXT("A petal drifts downwind"), Petal.At.X > 60);
    TestTrue(TEXT("It grows in"), Petal.Size() > 0.9f);
    for (int32 I = 0; I < 600 && Petal.Alive(); ++I)
        Petal.Step(FVector2D(1, 0), 0.6f, 1 / 30.f);
    TestFalse(TEXT("It lands or expires"), Petal.Alive());
    TestEqual(TEXT("A finished mote has no size"), Petal.Size(), 0.f);
    return true;
}
#endif
