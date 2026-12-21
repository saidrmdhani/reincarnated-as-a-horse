#include "Features/PlanetGround/PlanetGroundActor.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/GenerationField/GenerationField.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"

PlanetGroundArt::FRequest PlanetGroundArt::FromCommandLine(const TCHAR* CommandLine)
{
    FRequest Request;
    FParse::Value(CommandLine, TEXT("PlanetSeed="), Request.Seed);
    FParse::Value(CommandLine, TEXT("PlanetDepth="), Request.Depth);
    FParse::Value(CommandLine, TEXT("PlanetStep="), Request.Step);
    Request.Depth = FMath::Clamp(Request.Depth, 1, 5); // Depth 5 holds 10,242 cells; more takes too long to simulate.
    Request.Step = FMath::Clamp(Request.Step, 0, 2000);
    // Plain C++ so the whole value is kept and tested natively: Tools/check PlanetGround/anchor.
    if (const auto Anchor = planetground::anchorFromCommandLine(TCHAR_TO_UTF8(CommandLine)))
    {
        Request.bHasAnchor = true;
        Request.Anchor = *Anchor;
    }
    return Request;
}

APlanetGroundSnapshot::APlanetGroundSnapshot()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false; // Only while a client's simulation runs.
}

void APlanetGroundSnapshot::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(APlanetGroundSnapshot, Seed, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(APlanetGroundSnapshot, Depth, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(APlanetGroundSnapshot, Step, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(APlanetGroundSnapshot, Face, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(APlanetGroundSnapshot, U, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(APlanetGroundSnapshot, V, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(APlanetGroundSnapshot, WorldDigest, COND_InitialOnly);
}

void APlanetGroundSnapshot::Configure(const PlanetGroundArt::FRequest& Request)
{
    Seed = Request.Seed;
    Depth = Request.Depth;
    Step = Request.Step;
    // The server simulates here, before the actor first replicates, because the anchor and the
    // digest go out in the initial bunch. That happens once at startup, before anyone joins.
    Simulated = planetground::simulate(Seed, Depth, Step);
    WorldDigest = uint64(planetground::digest(Simulated));
    // Check the anchor with the patch count the field will build, so a refusal shows up here and
    // not only as test ground later. The field may still be configured differently by a caller;
    // UPlanetGroundFeature::Fill checks again with the real count.
    const genfield::Layout FieldLayout = GenerationFieldMesh::FromCommandLine(FCommandLine::Get()).layout;
    const FIntPoint Patches(FieldLayout.patchesX, FieldLayout.patchesY);
    auto Check = [&](const planetground::Anchor& A) { return planetground::place(Simulated, A, {}, Patches.X, Patches.Y); };
    planetground::Anchor Anchor = Request.bHasAnchor ? Request.Anchor : planetground::temperate(Simulated);
    if (Request.bHasAnchor)
        if (const planetground::Placed Placed = Check(Anchor); !Placed.ok())
        {
            UE_LOG(LogTemp, Warning, TEXT("PlanetGround refused -PlanetAnchor=%d,%f,%f for %dx%d patches: %s. Using the temperate anchor."),
                   Anchor.face, Anchor.u, Anchor.v, Patches.X, Patches.Y, UTF8_TO_TCHAR(Placed.error.c_str()));
            Anchor = planetground::temperate(Simulated);
        }
    if (const planetground::Placed Placed = Check(Anchor); !Placed.ok())
        UE_LOG(LogTemp, Error, TEXT("PlanetGround cannot place the anchor face %d u %f v %f for %dx%d patches either: %s. Every peer will keep the test ground."),
               Anchor.face, Anchor.u, Anchor.v, Patches.X, Patches.Y, UTF8_TO_TCHAR(Placed.error.c_str()));
    Face = uint8(Anchor.face);
    U = Anchor.u;
    V = Anchor.v;
}

void APlanetGroundSnapshot::BeginPlay()
{
    Super::BeginPlay();
    SimulationStart = FPlatformTime::Seconds();
    if (Simulated.world)
    {
        // The server simulated in Configure.
        Finish(MoveTemp(Simulated), 0);
        Simulated = {};
        return;
    }
    // A client receives the initial properties before BeginPlay. Simulating takes about 250 ms at
    // the default depth and seconds at the deepest, so it runs on a background task that captures
    // only the three numbers it needs. The field waits for its source meanwhile.
    const uint32 S = Seed;
    const int32 D = Depth;
    const int32 T = Step;
    Simulation = UE::Tasks::Launch(
        UE_SOURCE_LOCATION, [S, D, T] { return planetground::simulate(S, D, T); }, UE::Tasks::ETaskPriority::BackgroundNormal);
    SetActorTickEnabled(true);
}

void APlanetGroundSnapshot::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!Simulation.IsValid() || !Simulation.IsCompleted())
        return;
    SetActorTickEnabled(false);
    planetground::Snapshot Snap = Simulation.GetResult();
    Simulation = {};
    Finish(MoveTemp(Snap), FPlatformTime::Seconds() - SimulationStart);
}

void APlanetGroundSnapshot::Finish(planetground::Snapshot Snap, double Seconds)
{
    const uint64 Mine = uint64(planetground::digest(Snap));
    const bool bClient = GetNetMode() == NM_Client;
    UE_LOG(LogTemp, Display, TEXT("PlanetGround snapshot seed %u depth %d step %d face %d u %.7f v %.7f world %016llx in %.0f ms on %s"), Seed,
           Depth, Step, int32(Face), U, V, Mine, Seconds * 1000, bClient ? TEXT("client") : TEXT("server"));
    UPlanetGroundFeature* Feature = GetWorld() ? GetWorld()->GetSubsystem<UPlanetGroundFeature>() : nullptr;
    if (!Feature)
        return;
    if (bClient && Mine != WorldDigest)
    {
        UE_LOG(LogTemp, Error,
               TEXT("PlanetGround desync: this client simulated world %016llx but the server has %016llx. Refusing planet ground; ")
                   TEXT("the generation field stays unbuilt here. Server and clients must share a platform until the simulation is deterministic."),
               Mine, WorldDigest);
        Feature->Refuse();
        return;
    }
    Feature->Install(MoveTemp(Snap), {int32(Face), U, V});
}

void UPlanetGroundFeature::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    // Initialize runs on every peer before any feature's OnWorldBeginPlay, so the field cannot
    // build its fixture ground first.
    if (UGenerationFieldFeature* Field = Collection.InitializeDependency<UGenerationFieldFeature>())
        Field->SetSource([this](genfield::Field& Next) { return Fill(Next); });
    else
        UE_LOG(LogTemp, Warning, TEXT("PlanetGround needs -PastureFeatures=GenerationField as well"));
}

void UPlanetGroundFeature::Deinitialize()
{
    if (UGenerationFieldFeature* Field = GetWorld() ? GetWorld()->GetSubsystem<UGenerationFieldFeature>() : nullptr)
        Field->SetSource(FGenerationFieldSource());
    Super::Deinitialize();
}

void UPlanetGroundFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_Client)
        return;
    FActorSpawnParameters Params;
    Params.bDeferConstruction = true;
    auto* Spawned = World.SpawnActor<APlanetGroundSnapshot>(APlanetGroundSnapshot::StaticClass(), FTransform::Identity, Params);
    if (!Spawned)
        return;
    Spawned->Configure(PlanetGroundArt::FromCommandLine(FCommandLine::Get()));
    Spawned->FinishSpawning(FTransform::Identity);
}

void UPlanetGroundFeature::Refuse()
{
    Snap = {};
    Arena = {};
    ArenaPatches = FIntPoint::ZeroValue;
    bDesynced = true;
}

void UPlanetGroundFeature::Install(planetground::Snapshot InSnapshot, const planetground::Anchor& InAnchor)
{
    Snap = MoveTemp(InSnapshot);
    Where = InAnchor;
    Arena = {};
    ArenaPatches = FIntPoint::ZeroValue;
    bRefused = false;
    bDesynced = false;
    // If the field already exists it is waiting for this; otherwise its BeginPlay will ask.
    if (AGenerationField* Field = AGenerationField::Find(GetWorld()))
        Field->Refresh();
}

bool UPlanetGroundFeature::Fill(genfield::Field& Next)
{
    if (bDesynced || !Snap.world)
        return false; // Wait for the snapshot, or forever if this peer's world differs from the server's.
    if (bRefused)
        return true; // Keep the fixture ground rather than build nothing.
    const FIntPoint Patches(Next.layout.patchesX, Next.layout.patchesY);
    if (Patches != ArenaPatches)
    {
        const planetground::Placed Placed = planetground::place(Snap, Where, {}, Patches.X, Patches.Y);
        if (!Placed.ok())
        {
            UE_LOG(LogTemp, Error, TEXT("PlanetGround cannot place face %d u %f v %f: %s. Keeping the test ground."), Where.face, Where.u,
                   Where.v, UTF8_TO_TCHAR(Placed.error.c_str()));
            bRefused = true;
            return true;
        }
        // Arena keeps one Ground for this snapshot and patch count, so every later call hands the
        // field the same shared pointer and AGenerationField::Refresh does not rebuild for nothing.
        Arena = planetground::toArena(Placed.field, Next.layout);
        ArenaPatches = Patches;
    }
    if (AGenerationField* Field = AGenerationField::Find(GetWorld()); Field && !bReadoutQueued)
    {
        bReadoutQueued = true;
        Field->WhenBuilt([this](AGenerationField& Built) {
            const genfield::Layout& L = Built.Definition().layout;
            LogReadout(FVector(L.originX + L.patchSize * L.patchesX / 2, L.originY + L.patchSize * L.patchesY / 2, 0));
        });
    }
    const genfield::Preset Preset = Next.preset;
    Next = Arena;
    Next.preset = Preset; // Unused with a ground, but keeps the field's log line honest.
    return true;
}

bool UPlanetGroundFeature::ReadoutAt(const FVector& World, planetground::Readout& Out, genfield::Sample& Sample) const
{
    const AGenerationField* Field = AGenerationField::Find(GetWorld());
    // Another slice (StreamFord) may wrap this ground, so the field's ground need not be ours; the
    // planet readout still applies wherever the field covers the same patches.
    if (!Field || !Field->IsBuilt() || !Arena.ground || Field->Definition().layout.patchesX != Arena.layout.patchesX ||
        Field->Definition().layout.patchesY != Arena.layout.patchesY)
        return false;
    const auto& Framed = static_cast<const planetground::ArenaGround&>(*Arena.ground);
    const auto& Planet = static_cast<const planetground::Ground&>(Framed.planet());
    Out = Planet.readout(Framed.planetX(World.X), Framed.planetY(World.Y));
    Sample = Field->SampleAt(World);
    return true;
}

void UPlanetGroundFeature::LogReadout(const FVector& World) const
{
    planetground::Readout R;
    genfield::Sample S;
    if (!ReadoutAt(World, R, S))
    {
        UE_LOG(LogTemp, Display, TEXT("PlanetGround readout: no planet ground yet"));
        return;
    }
    UE_LOG(LogTemp, Display,
           TEXT("PlanetGround readout at %.0f %.0f: face %d u %.7f v %.7f cell %d, %.1f m, %.1f C, rain %.3f, soil %.2f, groundwater %.2f, ")
               TEXT("sediment %.0f, relief %.1f cm | field Z %.1f, soil %.2f, wetness %.2f, exclusion %.2f, path %.2f"),
           World.X, World.Y, R.surface.face, R.surface.u, R.surface.v, R.cell, R.elevation, R.temperature, R.meanRain, R.soil, R.groundwater,
           R.sediment, R.relief, S.height, S.soil, S.wetness, S.exclusion, S.path);
}

namespace
{
// PlanetGround.Readout [X Y]: the sampled point under the first local pawn, or at X Y.
FAutoConsoleCommandWithWorldAndArgs GPlanetGroundReadout(
    TEXT("PlanetGround.Readout"), TEXT("Logs what the planet simulation says under your horse, or at X Y."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
        const UPlanetGroundFeature* Feature = World ? World->GetSubsystem<UPlanetGroundFeature>() : nullptr;
        if (!Feature)
            return;
        FVector At = FVector::ZeroVector;
        if (Args.Num() >= 2)
            At = FVector(FCString::Atod(*Args[0]), FCString::Atod(*Args[1]), 0);
        else if (const APlayerController* PC = World->GetFirstPlayerController(); PC && PC->GetPawn())
            At = PC->GetPawn()->GetActorLocation();
        Feature->LogReadout(At);
    }));
} // namespace
