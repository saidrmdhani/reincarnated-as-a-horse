#include "Features/RegionalNavigation/RegionalNavigationActor.h"
#include "Features/RegionalNavigation/RegionalNavigation.h"
#include "Features/GlobeEntry/GlobeEntryActor.h"
#include "Features/LocalSky/LocalSkyActor.h"
#include "Features/MeadowVista/MeadowVistaActor.h"
#include "Features/Weather/Soundscape.h"
#include "Components/AudioComponent.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/GameStateBase.h"
#include "Materials/MaterialInstanceDynamic.h"

ARegionalNavigation::ARegionalNavigation()
{
    PrimaryActorTick.bCanEverTick = true;
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

void ARegionalNavigation::EndPlay(const EEndPlayReason::Type Reason)
{
    if (Creek) Creek->Stop();
    Super::EndPlay(Reason);
}

void ARegionalNavigation::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!bAttempted)
    {
        const auto* Entry = GetWorld()->GetSubsystem<UGlobeEntryFeature>();
        if (!Entry || !Entry->IsReady() || !Entry->GetFord()) return;
        const auto P = regionalnavigation::plan(Entry->GetRegion(), Entry->GetFord());
        bAttempted = true;
        if (!P.valid)
        {
            UE_LOG(LogTemp, Warning, TEXT("RegionalNavigation: no safe site for the mill and direction board"));
            SetActorTickEnabled(false);
            return;
        }
        Water = FVector(P.water.x, P.water.y, P.water.z);
        auto Box = [&](const FVector& At, const FVector& Extent, double Yaw) {
            auto* Shape = NewObject<UBoxComponent>(this);
            Shape->SetupAttachment(RootComponent);
            Shape->SetRelativeLocation(At);
            Shape->SetRelativeRotation(FRotator(0, Yaw, 0));
            Shape->SetBoxExtent(Extent);
            Shape->SetCollisionProfileName(TEXT("BlockAll"));
            Shape->RegisterComponent();
        };
        const FVector Mill(P.mill.x, P.mill.y, P.mill.z);
        const FVector Board(P.board.x, P.board.y, P.board.z);
        Box(Mill + FVector(0, 0, 300), FVector(220, 220, 300), 0);
        Box(Board + FVector(0, 0, 95), FVector(10, 10, 95), 0);
        if (GetNetMode() != NM_DedicatedServer)
        {
            auto* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
            auto* Cylinder = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
            auto* Cone = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cone.Cone"));
            auto Part = [&](USceneComponent* Parent, UStaticMesh* Mesh, FVector At, FVector Scale, FRotator Rot, FLinearColor Tint) {
                if (!Mesh) return;
                auto* C = NewObject<UStaticMeshComponent>(this);
                C->SetupAttachment(Parent); C->SetStaticMesh(Mesh);
                C->SetRelativeLocation(At); C->SetRelativeRotation(Rot); C->SetRelativeScale3D(Scale);
                C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                auto* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
                if (Base) if (auto* M = UMaterialInstanceDynamic::Create(Base, this)) { M->SetVectorParameterValue(TEXT("Color"), Tint); C->SetMaterial(0, M); }
                C->RegisterComponent();
            };
            const FLinearColor Cream(0.8f, 0.68f, 0.48f), Red(0.55f, 0.06f, 0.03f), Wood(0.22f, 0.1f, 0.045f), Sail(0.85f, 0.8f, 0.65f);
            Part(RootComponent, Cylinder, Mill + FVector(0,0,300), FVector(4.4,4.4,6), FRotator::ZeroRotator, Cream);
            Part(RootComponent, Cone, Mill + FVector(0,0,750), FVector(5,5,3), FRotator::ZeroRotator, Red);
            Part(RootComponent, Cube, Board + FVector(0,0,95), FVector(.2,.2,1.9), FRotator::ZeroRotator, Wood);
            Part(RootComponent, Cube, Board + FVector(0,0,180), FVector(1.4,.35,.45), FRotator(0,P.boardYaw,0), Wood);
            // Two small chevrons make the board point toward the landmark from either approach.
            const double Direction = FMath::DegreesToRadians(P.boardYaw);
            const FVector Tip = Board + FVector(65 * FMath::Cos(Direction), 65 * FMath::Sin(Direction), 180);
            for (double Side : {-1.0, 1.0})
                Part(RootComponent, Cube, Tip - FVector(14 * FMath::Cos(Direction), 14 * FMath::Sin(Direction), 0),
                     FVector(.6,.09,.12), FRotator(0,P.boardYaw + Side * 30,0), Cream);
            Rotor = NewObject<USceneComponent>(this, TEXT("Rotor"));
            Rotor->SetupAttachment(RootComponent);
            Rotor->SetRelativeLocation(Mill + FVector(-235,0,520));
            Rotor->RegisterComponent();
            // Reuse the MeadowVista fan and its axle. The engine fallback keeps the four sails
            // visible when that optional imported mesh is absent.
            UStaticMesh* Fan = LoadObject<UStaticMesh>(nullptr, *MeadowVistaArt::MeshPath(vista::Kind::WindmillFan), nullptr, LOAD_NoWarn | LOAD_Quiet);
            if (Fan)
            {
                auto* C = NewObject<UStaticMeshComponent>(this);
                C->SetupAttachment(Rotor); C->SetStaticMesh(Fan);
                C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                auto* Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Features/PineValley/Paint.Paint"), nullptr, LOAD_NoWarn | LOAD_Quiet);
                if (Paint) C->SetMaterial(0, Paint);
                C->RegisterComponent();
            }
            else
                for (int i = 0; i < 4; ++i)
                {
                    const double A = i * PI / 2;
                    Part(Rotor, Cube, FVector(0, 155 * FMath::Cos(A), 155 * FMath::Sin(A)), FVector(.08,3.1,.38), FRotator(0,0,i*90), Sail);
                }
        }
    }
    if (!bAttempted) return;
    if (!Creek && GetNetMode() != NM_DedicatedServer && Water != FVector::ZeroVector)
    {
        SoundRetry -= DeltaSeconds;
        if (SoundRetry <= 0)
        {
            Creek = USoundscape::AddWater(GetWorld(), Water, 2600);
            SoundRetry = 2;
        }
    }
    if (Rotor)
    {
        vista::Wind Wind;
        if (const auto* Sky = ALocalSkyState::Find(GetWorld()))
        {
            localsky::State State;
            if (Sky->StateNow(State)) Wind = {State.air.windHeading, State.air.windSpeed};
        }
        if (const auto* State = GetWorld()->GetGameState())
            Rotor->SetRelativeRotation(FRotator(0, 0, vista::fanDegrees(State->GetServerWorldTimeSeconds(), Wind)));
    }
}

void URegionalNavigationFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    World.SpawnActor<ARegionalNavigation>();
}
