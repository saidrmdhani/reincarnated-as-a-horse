#include "Features/MeadowCover/MeadowCoverActor.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/GenerationField/GenerationField.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Pasture.h"

FString MeadowCoverArt::MeshPath(meadow::Clump Clump, bool bDry)
{
    static const TCHAR* Names[] = {TEXT("FineGrass"), TEXT("ArchedGrass"), TEXT("BroadGrass"), TEXT("SeedGrass"), TEXT("WhiteFlowers"),
                                   TEXT("YellowFlowers")};
    static_assert(UE_ARRAY_COUNT(Names) == meadow::ClumpCount);
    const FString Name = Clump < meadow::kGrassClumps ? FString::Printf(TEXT("SM_Meadow_%s_%s"), Names[Clump], bDry ? TEXT("Dry") : TEXT("Lush"))
                                                      : FString::Printf(TEXT("SM_Meadow_%s"), Names[Clump]);
    return FString::Printf(TEXT("/Game/Features/MeadowCover/%s.%s"), *Name, *Name);
}

meadow::Preset MeadowCoverArt::FromCommandLine(const TCHAR* CommandLine)
{
    FString Name;
    meadow::Preset Preset =
        FParse::Value(CommandLine, TEXT("MeadowPreset="), Name) && Name.Equals(TEXT("Dry"), ESearchCase::IgnoreCase) ? meadow::dry() : meadow::lush();
    int32 Flowers = 1;
    if (FParse::Value(CommandLine, TEXT("MeadowFlowers="), Flowers))
        Preset.flowers = Flowers != 0;
    return Preset;
}

FVector MeadowCoverArt::Wake(const FVector& Lag, const FVector& Feet, float DeltaSeconds)
{
    const FVector Behind = Lag - Feet;
    // A teleport or a fresh horse starts with no wake.
    if (Behind.SizeSquared() > FMath::Square(4 * MaxWake))
        return Feet;
    const FVector Eased = Feet + Behind * FMath::Exp(-FMath::Max(DeltaSeconds, 0.f) / 0.45f);
    return Feet + (Eased - Feet).GetClampedToMaxSize(MaxWake);
}

void MeadowCoverArt::FHoofWakes::Write(UWorld& World, UMaterialParameterCollectionInstance& Params, float DeltaSeconds)
{
    FVector View = FVector::ZeroVector;
    if (const auto* PC = World.GetFirstPlayerController(); PC && PC->PlayerCameraManager)
        View = PC->PlayerCameraManager->GetCameraLocation();
    struct FFoot
    {
        FVector At, Tail;
        double Distance;
    };
    TArray<FFoot, TInlineAllocator<16>> Feet;
    TMap<TWeakObjectPtr<const AActor>, FVector> Next;
    for (TActorIterator<AHorseRunner> It(&World); It; ++It)
    {
        const FVector At = It->GetActorLocation() - FVector(0, 0, It->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
        const FVector* Was = Lag.Find(*It);
        const FVector Tail = Was ? Wake(*Was, At, DeltaSeconds) : At;
        Next.Add(*It, Tail);
        Feet.Add({At, Tail, FVector::DistSquared(At, View)});
    }
    Lag = MoveTemp(Next);
    Feet.Sort([](const FFoot& A, const FFoot& B) { return A.Distance < B.Distance; });
    for (int32 I = 0; I < 4; ++I)
    {
        const bool bAny = I < Feet.Num();
        Params.SetVectorParameterValue(*FString::Printf(TEXT("Hoof%d"), I),
                                       bAny ? FLinearColor(Feet[I].At.X, Feet[I].At.Y, Feet[I].At.Z, 1) : FLinearColor(0, 0, -100000, 0));
        Params.SetVectorParameterValue(*FString::Printf(TEXT("Trail%d"), I),
                                       bAny ? FLinearColor(Feet[I].Tail.X, Feet[I].Tail.Y, Feet[I].Tail.Z, 1) : FLinearColor(0, 0, -100000, 0));
    }
}

AMeadowCover::AMeadowCover()
{
    bReplicates = false;
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickInterval = 0.25f;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Origin")));
}

void AMeadowCover::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (bWaiting)
        return;
    // On a client the field arrives by replication after this actor begins play.
    if (AGenerationField* Field = AGenerationField::Find(GetWorld()))
    {
        bWaiting = true;
        SetActorTickEnabled(false);
        TWeakObjectPtr<AMeadowCover> Self(this);
        Field->WhenBuilt([Self](AGenerationField& Built) {
            if (Self.IsValid())
                Self->Build(Built);
        });
    }
}

void AMeadowCover::Build(AGenerationField& Field)
{
    const meadow::Preset Preset = MeadowCoverArt::FromCommandLine(FCommandLine::Get());
    const genfield::Field& Definition = Field.Definition();
    TArray<TArray<FTransform>> Transforms;
    Transforms.SetNum(meadow::ClumpCount);
    for (int32 PY = 0; PY < Definition.layout.patchesY; ++PY)
        for (int32 PX = 0; PX < Definition.layout.patchesX; ++PX)
        {
            const meadow::PatchCover Cover = meadow::plan(Definition, Preset, {PX, PY});
            if (!Cover.ok())
            {
                UE_LOG(LogTemp, Error, TEXT("MeadowCover patch %d,%d: %s"), PX, PY, UTF8_TO_TCHAR(Cover.error.c_str()));
                continue;
            }
            for (int32 K = 0; K < meadow::ClumpCount; ++K)
                for (const meadow::Instance& I : Cover.clumps[K])
                    // Roots sink 1 cm so no clump floats over a facet edge.
                    Transforms[K].Emplace(FRotator(0, I.yaw, 0), FVector(I.x, I.y, I.z - 1), FVector(I.scale));
        }
    UStaticMesh* Fallback = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Features/PineValley/Tuft.Tuft"), nullptr, LOAD_NoWarn | LOAD_Quiet);
    int32 Total = 0;
    for (int32 K = 0; K < meadow::ClumpCount; ++K)
    {
        const auto Clump = meadow::Clump(K);
        UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *MeadowCoverArt::MeshPath(Clump, Preset.dry), nullptr, LOAD_NoWarn | LOAD_Quiet);
        if (!Mesh && K < meadow::kGrassClumps)
            Mesh = Fallback; // Until Tools/MeadowCover/import_clumps.py has run.
        Counts[K] = Mesh ? Transforms[K].Num() : 0;
        if (!Mesh || Transforms[K].IsEmpty())
            continue;
        auto* Batch = NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
        Batch->SetupAttachment(GetRootComponent());
        Batch->SetStaticMesh(Mesh);
        Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        // No shadows, so grass never darkens the legs.
        Batch->SetCastShadow(false);
        Batch->bAffectDistanceFieldLighting = false;
        Batch->SetCullDistances(FadeStart, FadeEnd);
        Batch->WorldPositionOffsetDisableDistance = WindEnd;
        Batch->RegisterComponent();
        Batch->AddInstances(Transforms[K], false, true);
        Batches.Add(Batch);
        Total += Counts[K];
    }
    UE_LOG(LogTemp, Display, TEXT("MeadowCover %s: %d instances in %d batches (grass %d %d %d %d, flowers %d %d), meshes %s"), ANSI_TO_TCHAR(Preset.name),
           Total, Batches.Num(), Counts[0], Counts[1], Counts[2], Counts[3], Counts[4], Counts[5],
           LoadObject<UStaticMesh>(nullptr, *MeadowCoverArt::MeshPath(meadow::FineGrass, false), nullptr, LOAD_NoWarn | LOAD_Quiet)
               ? TEXT("imported")
               : TEXT("missing, using Pine Valley tufts and no flowers"));
}

UMeadowWind::UMeadowWind()
{
    PrimaryComponentTick.bCanEverTick = true;
}

void UMeadowWind::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    const auto* State = GetWorld()->GetGameState();
    auto* Params = Weather ? GetWorld()->GetParameterCollectionInstance(Weather) : nullptr;
    if (!State || !Params)
        return;
    // Server time keeps every client's gusts in step without replication.
    const double Time = State->GetServerWorldTimeSeconds();
    const float Heading = 1.25f + 0.3f * FMath::Sin(Time * 0.05);
    const float Gust = 0.85f + 0.35f * FMath::Sin(Time * 0.21) + 0.2f * FMath::Sin(Time * 0.53 + 1.3);
    Params->SetVectorParameterValue(TEXT("Wind"), FLinearColor(FMath::Cos(Heading), FMath::Sin(Heading), Gust, 0));
    Wakes.Write(*GetWorld(), *Params, DeltaTime);
}

void UMeadowCoverFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_DedicatedServer || !FApp::CanEverRender())
        return;
    auto* Cover = World.SpawnActor<AMeadowCover>();
    if (!Cover)
        return;
    // Pine Valley's own motion already drives the collection on its map.
    if (UWorld::RemovePIEPrefix(World.GetMapName()) != TEXT("PineTrail"))
    {
        auto* Wind = NewObject<UMeadowWind>(Cover, TEXT("Wind"));
        Wind->Weather = LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/Game/Features/PineValley/Weather.Weather"), nullptr,
                                                                 LOAD_NoWarn | LOAD_Quiet);
        Wind->RegisterComponent();
    }
}
