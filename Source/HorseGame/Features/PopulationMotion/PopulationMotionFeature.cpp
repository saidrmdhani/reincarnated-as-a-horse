#include "Features/PopulationMotion/PopulationMotionFeature.h"
#include "Features/PopulationMotion/PopulationMotion.h"
#include "Features/Planet/PlanetFeature.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Net/UnrealNetwork.h"

APopulationMotionObserver::APopulationMotionObserver()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
}

void APopulationMotionObserver::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(APopulationMotionObserver, Observation);
}

void APopulationMotionObserver::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!HasAuthority()) return;
    Accumulator += DeltaSeconds;
    if (Accumulator < 1.f) return;
    Accumulator = 0;
    RefreshObservation();
}

void APopulationMotionObserver::RefreshObservation()
{
    FPopulationMotionObservation Next;
    TActorIterator<APlanetAtlas> Atlas(GetWorld());
    if (Atlas)
    {
        const planet::World* Model = Atlas->GetModel();
        const int32 Site = Atlas->Site;
        if (Model && Site >= 0 && Site < Model->size())
        {
            const auto Sample = populationmotion::observe(Model->cells[Site]);
            Next.bAvailable = true;
            Next.Site = Site;
            Next.Step = Atlas->GetCompletedStep();
            Next.GrazerDensity = Sample.grazerDensity;
            Next.PredatorDensity = Sample.predatorDensity;
            Next.Forage = Sample.forage;
            Next.SurfaceWater = Sample.water;
            Next.Origin = Sample.origin;
            Next.Genes = Sample.genes;
        }
    }
    Observation = Next;
}

void UPopulationMotionFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() != NM_Client)
        World.SpawnActor<APopulationMotionObserver>();
}
