#include "Features/PaddockField/PaddockField.h"
#include "Features/PaddockField/PaddockMotion.h"

#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/BiomeRecipes/BiomeRecipesActor.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/MeadowReview/MeadowReview.h"
#include "Features/MeadowVista/MeadowVistaActor.h"
#include "Features/PaddockFlop/PaddockFlop.h"
#include "Features/PaddockMouth/PaddockMouth.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Pasture.h"
#include "TimerManager.h"

namespace
{
genfield::Field PaddockGround()
{
    auto Ground = review::field();
    uint32 Seed = uint32(review::kSeed);
    FParse::Value(FCommandLine::Get(), TEXT("FieldSeed="), Seed);
    Ground.seed = Seed;
    return Ground;
}

// Leave the runout and the toy court open. Both planting and physics use the same field.
std::vector<biome::Override> PaddockClearings(const genfield::Field& Ground)
{
    auto Out = review::clearings(Ground);
    const auto A = review::local(Ground, -1850, -600);
    const auto B = review::local(Ground, 1700, -600);
    Out.push_back({"CartCourt", A.x, A.y, B.x, B.y, 1250, true, true, false});
    const auto C = review::local(Ground, 1000, 1500);
    Out.push_back({"HillShoulder", C.x, C.y, C.x, C.y, 1350, true, true, false});
    return Out;
}

// Timber bays are visual instances. A single smooth collision face per side spans all posts,
// preventing wheel snags at joins. The rails sit in the flat outer band of the field.
void BuildPaddockRails(UWorld& World, const genfield::Layout& L)
{
    auto* Fence = World.SpawnActor<AActor>();
    if (!Fence)
        return;
    auto* Root = NewObject<USceneComponent>(Fence);
    Fence->SetRootComponent(Root);
    Root->RegisterComponent();
    const bool bDraw = World.GetNetMode() != NM_DedicatedServer && FApp::CanEverRender();
    auto* Cube = bDraw ? LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")) : nullptr;
    auto* Paint = bDraw ? LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")) : nullptr;
    auto Batch = [&](FLinearColor Colour)
    {
        if (!Cube || !Paint)
            return static_cast<UInstancedStaticMeshComponent*>(nullptr);
        auto* Part = NewObject<UInstancedStaticMeshComponent>(Fence);
        Part->SetupAttachment(Root);
        Part->SetStaticMesh(Cube);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetCanEverAffectNavigation(false);
        if (auto* Tint = UMaterialInstanceDynamic::Create(Paint, Fence))
        {
            Tint->SetVectorParameterValue(TEXT("Color"), Colour);
            Part->SetMaterial(0, Tint);
        }
        Part->RegisterComponent();
        return Part;
    };
    auto* Oak = Batch({.205f, .085f, .040f});
    auto* Honey = Batch({.45f, .238f, .105f});
    auto* Cream = Batch({.81f, .65f, .393f});
    auto* Meadow = Batch({.18f, .29f, .084f});
    if (Meadow)
        Meadow->AddInstance(FTransform(FRotator::ZeroRotator, FVector(0, 0, -56), FVector(290, 290, 1)));
    const double X = L.originX + 45, Y = L.originY + 45;
    const double W = L.patchSize * L.patchesX - 90, H = L.patchSize * L.patchesY - 90;
    auto Side = [&](FVector Corner, double Yaw, double Length)
    {
        const FTransform Frame(FRotator(0, Yaw, 0), Corner);
        auto* Rail = NewObject<UBoxComponent>(Fence);
        Rail->SetupAttachment(Root);
        Rail->SetBoxExtent(FVector(Length / 2 + 10, 12, 85));
        Rail->SetRelativeTransform(FTransform(FVector(Length / 2, 0, 85)) * Frame);
        Rail->SetCollisionProfileName(TEXT("BlockAll"));
        Rail->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
        Rail->RegisterComponent();
        if (!Oak || !Honey || !Cream)
            return;
        const int32 Count = FMath::RoundToInt(Length / 335);
        const double Span = Length / Count;
        for (int32 I = 0; I < Count; ++I)
        {
            const double U = Span * I;
            auto Timber = [&](UInstancedStaticMeshComponent* Wood, double Along, double Z, FVector Size, double Pitch = 0)
            {
                Wood->AddInstance(FTransform(FRotator(Pitch, 0, 0), FVector(Along, 0, Z), Size / 100) * Frame);
            };
            Timber(Oak, U, 90, {24, 24, 180});
            Timber(I % 4 ? Honey : Cream, U, 181, {27, 27, 9});
            for (double Height : {33., 95., 157.})
                Timber(Honey, U + Span / 2, Height, {Span - 22, 11, 22});
            if (I == 0 || I == Count - 1)
                Timber(Oak, U + Span / 2, 95, {FMath::Sqrt(Span * Span + 124 * 124) - 22, 10, 14},
                       FMath::RadiansToDegrees(FMath::Atan2(I ? -124. : 124., Span)));
        }
    };
    Side({X, Y, 0}, 0, W);
    Side({X + W, Y, 0}, 90, H);
    Side({X + W, Y + H, 0}, 180, W);
    Side({X, Y + H, 0}, -90, H);
}
} // namespace

void UPaddockFieldFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (!APastureState::UsesBuiltInArena(World.GetMapName()))
        return;
    const auto Ground = PaddockGround();
    BuildPaddockRails(World, Ground.layout);
    World.GetTimerManager().SetTimer(BoundsTimer, this, &UPaddockFieldFeature::GuardBounds, .25f, true);
    if (World.GetNetMode() != NM_DedicatedServer && FApp::CanEverRender() && !FParse::Param(FCommandLine::Get(), TEXT("PaddockBare")))
        PaddockMotion::Install(World);
    if (World.GetNetMode() == NM_Client)
        return;
    FActorSpawnParameters Params;
    Params.bDeferConstruction = true;
    if (auto* Field = World.SpawnActor<AGenerationField>(AGenerationField::StaticClass(), FTransform::Identity, Params))
    {
        Field->Configure(Ground);
        Field->FinishSpawning(FTransform::Identity);
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("PaddockBare")))
        return;
    if (auto* Cover = World.SpawnActor<ABiomeRecipes>(ABiomeRecipes::StaticClass(), FTransform::Identity, Params))
    {
        BiomeRecipesArt::FDefinition Def;
        Def.From = BiomeRecipesArt::PresetIndex(TEXT("AlpineMeadow"));
        Def.bVista = false;
        Cover->Configure(Def);
        Cover->ConfigureOverrides(PaddockClearings(Ground));
        Cover->FinishSpawning(FTransform::Identity);
    }
    if (auto* Farm = World.SpawnActor<AMeadowFarm>(AMeadowFarm::StaticClass(), FTransform::Identity, Params))
    {
        Farm->Configure(review::farmPlace(), review::wind());
        Farm->FinishSpawning(FTransform::Identity);
    }
}

void UPaddockFieldFeature::Deinitialize()
{
    if (UWorld* World = GetWorld())
        World->GetTimerManager().ClearTimer(BoundsTimer);
    Super::Deinitialize();
}

void UPaddockFieldFeature::GuardBounds()
{
    UWorld* World = GetWorld();
    if (auto* State = World->GetGameState<APastureState>(); State && !bArenaHidden)
    {
        // The replicated arena can arrive after the rail mesh on a joining client.
        TInlineComponentArray<UStaticMeshComponent*> Arena(State);
        for (auto* Mesh : Arena)
            Mesh->SetVisibility(false);
        bArenaHidden = true;
        if (World->GetNetMode() == NM_Client)
            World->GetTimerManager().ClearTimer(BoundsTimer);
    }
    if (World->GetNetMode() == NM_Client)
        return;
    const auto L = review::field().layout;
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
    {
        const FVector At = It->GetActorLocation();
        if (At.X < L.originX || At.X > L.originX + L.patchSize * L.patchesX ||
            At.Y < L.originY || At.Y > L.originY + L.patchSize * L.patchesY || At.Z < -200 || At.Z > 3000)
        {
            if (auto* Mouth = It->FindComponentByClass<UPaddockMouth>())
                Mouth->PrepareRescue();
            if (auto* Flop = It->FindComponentByClass<UPaddockFlop>())
                Flop->Rescue();
            Rescue(**It);
        }
    }
}

double UPaddockFieldFeature::GroundZ(const UWorld& World, double X, double Y)
{
    if (const auto* Field = AGenerationField::Find(&World); Field && Field->IsBuilt())
        return Field->SurfaceZ({X, Y, 0});
    return genfield::surfaceHeight(PaddockGround(), X, Y);
}

bool UPaddockFieldFeature::Rescue(AHorseRunner& Horse)
{
    UWorld* World = Horse.GetWorld();
    if (!Horse.HasAuthority() || !World || !World->GetSubsystem<UPaddockFieldFeature>() ||
        !APastureState::UsesBuiltInArena(World->GetMapName()))
        return false;
    // The first four are the regular starts. A second row and a quiet grass strip are
    // alternatives when riders, a cart or dropped cargo currently occupy a return point.
    const auto Starts = review::starts();
    const FCollisionQueryParams Query(TEXT("PaddockReturn"), false, &Horse);
    for (int32 I = 0; I < 20; ++I)
    {
        const review::Pose& Start = Starts[I % 8];
        const double X = I < 8 ? Start.x : -3500. + 520. * ((I - 8) / 4);
        const double Y = I < 8 ? Start.y : -850. + 300. * ((I - 8) % 4);
        const FVector Here(X, Y, GroundZ(*World, X, Y) + Horse.GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 8);
        const FRotator Facing(0, Start.yaw, 0);
        if (World->OverlapBlockingTestByChannel(Here + FVector(0, 0, 15), Facing.Quaternion(), ECC_Pawn,
                                                FCollisionShape::MakeBox(FVector(185, 85, 93)), Query))
            continue;
        Horse.GetCharacterMovement()->StopMovementImmediately();
        Horse.SetBase(static_cast<FMovementBaseInterfaceData*>(nullptr));
        if (!Horse.SetActorLocationAndRotation(Here, Facing, false, nullptr, ETeleportType::TeleportPhysics))
            continue;
        if (AController* Controller = Horse.GetController())
            Controller->SetControlRotation(Facing);
        Horse.ForceNetUpdate();
        return true;
    }
    return false;
}

void UPaddockFieldFeature::HorseReady(AHorseRunner& Horse)
{
    if (!APastureState::UsesBuiltInArena(Horse.GetWorld()->GetMapName()))
        return;
    // A horse crossing the chase ray must not retract the camera into our own saddle.
    Horse.GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
    if (Horse.HasAuthority())
        Rescue(Horse);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPaddockFieldLayout, "HorseGame.PaddockField.ReviewGroundAndStarts",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPaddockFieldLayout::RunTest(const FString& Parameters)
{
    const auto Ground = PaddockGround();
    const auto Hill = review::hillTop(Ground);
    TestTrue(TEXT("Raised crest"), genfield::surfaceHeight(Ground, Hill.x, Hill.y) > 400);
    TestTrue(TEXT("Dressed recipe and extra toy clearances are valid"),
             biome::validate(biome::single(biome::alpineMeadow(), PaddockClearings(Ground))).empty());
    for (const auto& Start : review::starts())
        TestTrue(TEXT("Returns stand on the flat"),
                 FMath::Abs(genfield::surfaceHeight(Ground, Start.x, Start.y)) < 12);
    return true;
}
#endif
