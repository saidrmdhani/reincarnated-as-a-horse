#include "Features/ConnectedCaves/ConnectedCavesFeature.h"

#include "Engine/World.h"
#include "Features/ConnectedCaves/ConnectedCaves.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/PlanetGround/PlanetGroundActor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

namespace
{
void LogReading(const FConnectedCaveReading& R)
{
    if (R.Status != 1)
    {
        const TCHAR* Reason = R.Status == 2 ? TEXT("invalid depth") : R.Status == 3 ? TEXT("planet field not ready") :
                               R.Status == 4 ? TEXT("horse outside the planet field") : TEXT("no request");
        UE_LOG(LogTemp, Display, TEXT("ConnectedCaves inspection unavailable: %s"), Reason);
        return;
    }
    UE_LOG(LogTemp, Display,
        TEXT("ConnectedCaves step %d at %.0f %.0f: depth %.1fm, passage %d, void %d, saturated %d, ")
        TEXT("ceiling %.1fm, floor %.1fm, stream %d, discharge %.4f; no surface connection inferred"),
        R.SnapshotStep, R.Location.X, R.Location.Y, R.DepthMetres, R.bPassage, R.bVoid, R.bSaturated,
        R.CeilingDepth, R.FloorDepth, R.bStream, R.Discharge);
}
}

UConnectedCavesRider::UConnectedCavesRider()
{
    SetIsReplicatedByDefault(true);
    PrimaryComponentTick.bCanEverTick = false;
}

void UConnectedCavesRider::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UConnectedCavesRider, Reading);
}

void UConnectedCavesRider::ServerInspect_Implementation(double DepthMetres)
{
    FConnectedCaveReading Next;
    Next.Sequence = Reading.Sequence + 1;
    Next.Status = 2;
    if (FMath::IsFinite(DepthMetres) && DepthMetres >= 0 && DepthMetres <= 3000)
    {
        Next.DepthMetres = DepthMetres;
        Next.Status = 3;
        const AActor* Horse = GetOwner();
        UWorld* World = GetWorld();
        const auto* Field = World ? AGenerationField::Find(World) : nullptr;
        const auto* Planet = World ? World->GetSubsystem<UPlanetGroundFeature>() : nullptr;
        if (Horse && Field && Field->IsBuilt() && Planet && Planet->IsReady() && !Planet->IsDesynced())
        {
            Next.Location = Horse->GetActorLocation();
            const genfield::Layout& Layout = Field->Definition().layout;
            const double X = Next.Location.X, Y = Next.Location.Y;
            const bool bInField = X >= Layout.originX && Y >= Layout.originY &&
                X <= Layout.originX + Layout.patchSize * Layout.patchesX &&
                Y <= Layout.originY + Layout.patchSize * Layout.patchesY;
            Next.Status = 4;
            if (bInField)
            {
                planetground::Readout Position;
                genfield::Sample Ground;
                Next.Status = 3;
                if (Planet->ReadoutAt(Next.Location, Position, Ground))
                {
                    const auto& Snapshot = Planet->GetSnapshot();
                    const planet::V Direction = planet::cube(Position.surface.face, Position.surface.u, Position.surface.v);
                    const auto At = connectedcaves::sample(*Snapshot.world, Direction, DepthMetres);
                    const auto Channel = connectedcaves::sample(*Snapshot.world, Direction, connectedcaves::CentreDepth);
                    if (At.valid && Channel.valid)
                    {
                        Next.Status = 1;
                        Next.SnapshotStep = Snapshot.step;
                        Next.SurfaceZ = Ground.height;
                        Next.bPassage = At.hasPassage;
                        Next.bVoid = At.inVoid;
                        Next.bSaturated = At.saturated;
                        Next.bStream = Channel.inVoid && Channel.discharge > 0;
                        Next.CeilingDepth = At.ceilingDepth;
                        Next.FloorDepth = At.floorDepth;
                        Next.Discharge = Channel.discharge;
                    }
                }
            }
        }
    }
    Reading = Next;
    LogReading(Reading);
    if (AActor* Owner = GetOwner())
        Owner->ForceNetUpdate();
}

void UConnectedCavesRider::OnRep_Reading()
{
    LogReading(Reading);
}

void UConnectedCavesFeature::HorseReady(AHorseRunner& Horse)
{
    AddReplicatedComponent<UConnectedCavesRider>(Horse);
}

namespace
{
// Console request is optional; a future field guide can consume GetReading() directly.
FAutoConsoleCommandWithWorldAndArgs GInspectCave(
    TEXT("ConnectedCaves.Inspect"), TEXT("Ask the server to inspect underground below your horse at a depth in metres."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
        const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
        APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
        auto* Rider = Pawn ? Pawn->FindComponentByClass<UConnectedCavesRider>() : nullptr;
        if (!Rider)
        {
            UE_LOG(LogTemp, Display, TEXT("ConnectedCaves inspection unavailable: no local horse or feature"));
            return;
        }
        if (Args.Num() > 1 || (Args.Num() == 1 && !Args[0].IsNumeric()))
        {
            UE_LOG(LogTemp, Display, TEXT("ConnectedCaves.Inspect expects one depth in metres"));
            return;
        }
        const double Depth = Args.Num() ? FCString::Atod(*Args[0]) : connectedcaves::CentreDepth;
        if (!FMath::IsFinite(Depth) || Depth < 0 || Depth > 3000)
        {
            UE_LOG(LogTemp, Display, TEXT("ConnectedCaves.Inspect depth must be between 0 and 3000 metres"));
            return;
        }
        Rider->ServerInspect(Depth);
    }));
}
