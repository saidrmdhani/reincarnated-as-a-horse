#include "Features/GlobeEntry/GlobeEntryActor.h"

#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/GlobeEntry/GlobeEntryFord.h"
#include "Features/GroundStreaming/GroundStreamingActor.h"
#include "Features/PineCorridor/PineCorridorTiles.h"
#include "Features/StreamBanks/StreamBanksActor.h"
#include "Features/RegionalNavigation/RegionalNavigation.h"
#include "Features/RegionalRide/DrainageWater.h"
#include "Features/StreamFord/StreamFordActor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "ProceduralMeshComponent.h"

GlobeEntryArt::FRequest GlobeEntryArt::FromCommandLine(const TCHAR* CommandLine)
{
    FRequest Request;
    globeentry::Settings& S = Request.Settings;
    uint32 Seed = S.seed;
    int32 Depth = S.depth, Step = S.step;
    double RadiusKm = S.scale.radiusMetres / 1000, Relief = S.scale.reliefScale;
    FParse::Value(CommandLine, TEXT("PlanetSeed="), Seed);
    FParse::Value(CommandLine, TEXT("PlanetDepth="), Depth);
    FParse::Value(CommandLine, TEXT("PlanetStep="), Step);
    FParse::Value(CommandLine, TEXT("GlobeRadiusKm="), RadiusKm);
    FParse::Value(CommandLine, TEXT("GlobeRelief="), Relief);
    Request.bFord = FParse::Param(CommandLine, TEXT("GlobeFord"));
    Request.bDrainageReplay = FParse::Param(CommandLine, TEXT("DrainageReplay"));
    Request.bDrainageBefore = FParse::Param(CommandLine, TEXT("DrainageBefore"));
    const StreamFordArt::FRequest FordOptions = StreamFordArt::FromCommandLine(CommandLine);
    Request.bFordClosed = FordOptions.bClosed;
    Request.Flood = FordOptions.Flood;
    Request.FordShift = FordOptions.FordShift;
    S.seed = Seed;
    S.depth = FMath::Clamp(Depth, 1, 5); // Depth 5 holds 10,242 cells; more takes too long to simulate.
    S.step = FMath::Clamp(Step, 0, 2000);
    // A whole number of 10 m, as PlanetGround requires.
    S.scale.radiusMetres = FMath::RoundToDouble(FMath::Clamp(RadiusKm, 1.0, 10000.0) * 100) * 10;
    S.scale.reliefScale = FMath::Clamp(Relief, 0.01, 1.0);
    FString Pick;
    if (FParse::Value(CommandLine, TEXT("GlobeRegion="), Pick, false))
    {
        TArray<FString> Parts;
        Pick.ParseIntoArray(Parts, TEXT(","));
        if (Parts.Num() == 2)
        {
            Request.Cell = FCString::Atoi(*Parts[0]);
            Request.Edge = FCString::Atoi(*Parts[1]);
        }
    }
    return Request;
}

const globeentry::Start* GlobeEntryArt::StartFor(const globeentry::Region& Region, int32 Slot)
{
    return Slot >= 0 && size_t(Slot) < Region.starts.size() ? &Region.starts[size_t(Slot)] : nullptr;
}

namespace
{
UGlobeEntryFeature* GlobeEntryFeatureOf(const UWorld* World)
{
    return World ? World->GetSubsystem<UGlobeEntryFeature>() : nullptr;
}

constexpr double GlobeEntryFarRecentre = 15000; // cm the viewer may move before the far field follows.
constexpr double GlobeEntryFarSnap = 5000;      // Far-field centres sit on a 50 m lattice.
constexpr uint32 GlobeEntryAnchorId = 0x7fff0000u;
constexpr double GlobeEntryStartLease = 15.0;
constexpr double GlobeEntryStartRetry = 0.25;

bool GlobeEntryStartOccupied(const UWorld& World, const AHorseRunner& Arriving, const globeentry::Start& Start)
{
    // A returning player may inherit a released slot while another horse is riding through it.
    const FVector2D At(Start.x, Start.y);
    for (TActorIterator<AHorseRunner> It(const_cast<UWorld*>(&World)); It; ++It)
    {
        const FVector Other = It->GetActorLocation();
        if (*It != &Arriving && FMath::Abs(Other.Z - Start.z) < 250 &&
            FVector2D::DistSquared(FVector2D(Other), At) < FMath::Square(350.0))
            return true;
    }
    return false;
}
} // namespace

// ---------------------------------------------------------------------------------------------
// The region actor.

AGlobeEntryRegion::AGlobeEntryRegion()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Origin")));
}

void AGlobeEntryRegion::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(AGlobeEntryRegion, Seed, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGlobeEntryRegion, Depth, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGlobeEntryRegion, Step, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGlobeEntryRegion, RadiusMetres, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGlobeEntryRegion, Relief, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGlobeEntryRegion, Cell, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGlobeEntryRegion, Edge, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGlobeEntryRegion, WorldDigest, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGlobeEntryRegion, RegionDigest, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGlobeEntryRegion, bFord, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGlobeEntryRegion, bFordClosed, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGlobeEntryRegion, Flood, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGlobeEntryRegion, FordShift, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGlobeEntryRegion, FordDigest, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGlobeEntryRegion, bDrainageReplay, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGlobeEntryRegion, bDrainageBefore, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGlobeEntryRegion, DrainageDigest, COND_InitialOnly);
}

AGlobeEntryRegion* AGlobeEntryRegion::Find(const UWorld* World)
{
    if (!World)
        return nullptr;
    TActorIterator<AGlobeEntryRegion> It(const_cast<UWorld*>(World));
    return It ? *It : nullptr;
}

globeentry::Settings AGlobeEntryRegion::MakeSettings() const
{
    globeentry::Settings S;
    S.seed = Seed;
    S.depth = Depth;
    S.step = Step;
    S.scale.radiusMetres = RadiusMetres;
    S.scale.reliefScale = Relief;
    return S;
}

void AGlobeEntryRegion::Configure(const GlobeEntryArt::FRequest& Request)
{
    const globeentry::Settings& S = Request.Settings;
    Seed = S.seed;
    Depth = S.depth;
    Step = S.step;
    RadiusMetres = S.scale.radiusMetres;
    Relief = S.scale.reliefScale;
    bFord = Request.bFord;
    bDrainageReplay = Request.bDrainageReplay;
    bDrainageBefore = Request.bDrainageBefore;
    if (bDrainageReplay)
    {
        Seed = 73; Depth = 4; Step = bDrainageBefore ? 874 : 875;
        bFord = false; // This separate watershed does not use the art valley's ford.
    }
    bFordClosed = Request.bFordClosed;
    Flood = Request.Flood;
    FordShift = Request.FordShift;
    // The server simulates here, before the actor first replicates, because the region and the
    // digests go out in the initial bunch. That happens once at startup.
    const double Start = FPlatformTime::Seconds();
    const globeentry::Settings Mine = MakeSettings();
    if (bDrainageReplay)
    {
        const auto Before = planetground::simulate(73, 4, 874);
        auto Next = std::make_shared<planet::World>(*Before.world);
        Next->tick();
        const planetground::Snapshot After{Next, 73, planetground::kSimulationVersion, Next->step};
        Simulated.Snap = bDrainageBefore ? Before : After;
        auto Scene = std::make_shared<regionalride::DrainageScene>(regionalride::buildDrainageScene(Before, After, Mine, bDrainageBefore));
        if (Scene->ok()) { Simulated.Region = Scene->region; DrainageDigest = Scene->digest; Simulated.Drainage = std::move(Scene); }
        else Simulated.Region.error = Scene->error;
    }
    else
    {
        Simulated.Snap = planetground::simulate(Seed, Depth, Step);
        if (Request.Cell != INDEX_NONE)
        {
            Simulated.Region = globeentry::regionAt(Simulated.Snap, Mine, Request.Cell, Request.Edge);
            if (!Simulated.Region.ok())
                UE_LOG(LogTemp, Warning, TEXT("GlobeEntry refused -GlobeRegion=%d,%d: %s. Choosing a region instead."), Request.Cell, Request.Edge,
                       UTF8_TO_TCHAR(Simulated.Region.error.c_str()));
        }
        if (Request.Cell == INDEX_NONE || !Simulated.Region.ok())
            Simulated.Region = globeentry::chooseRegion(Simulated.Snap, Mine);
    }
    WorldDigest = uint64(planetground::digest(Simulated.Snap));
    if (Simulated.Region.ok())
    {
        Cell = Simulated.Region.cell;
        Edge = Simulated.Region.edge;
        RegionDigest = uint64(globeentry::digest(Simulated.Region));
        if (bFord)
        {
            Simulated.Ford = globeentry::buildFord(Simulated.Region, bFordClosed, Flood, FordShift);
            if (Simulated.Ford.ground)
                FordDigest = uint64(stream::digest(*Simulated.Ford.ground));
        }
    }
    else
    {
        UE_LOG(LogTemp, Error, TEXT("GlobeEntry has no rideable region for seed %u step %d: %s. Riders stay in the arena."), Seed, Step,
               UTF8_TO_TCHAR(Simulated.Region.error.c_str()));
    }
    SimulationStart = Start;
}

void AGlobeEntryRegion::BeginPlay()
{
    Super::BeginPlay();
    if (GetNetMode() != NM_DedicatedServer)
    {
        Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Features/PineValley/Paint.Paint"));
        if (!Paint)
            Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"));
        Far = NewObject<UProceduralMeshComponent>(this, TEXT("GlobeEntryFar"));
        Far->SetupAttachment(GetRootComponent());
        Far->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Far->SetCastShadow(false);
        Far->RegisterComponent();
    }
    if (HasAuthority())
    {
        Finish(MoveTemp(Simulated), FPlatformTime::Seconds() - SimulationStart);
        Simulated = {};
        return;
    }
    SimulationStart = FPlatformTime::Seconds();
    if (Cell == INDEX_NONE)
    {
        if (UGlobeEntryFeature* Feature = GlobeEntryFeatureOf(GetWorld()))
            Feature->Refuse(TEXT("the server found no rideable region"));
        return;
    }
    // A client receives the initial properties before BeginPlay. It simulates on a background task
    // that captures only the numbers it needs, then rebuilds the server's region from cell and edge.
    const globeentry::Settings S = MakeSettings();
    const int32 C = Cell, E = Edge;
    const bool bBuildFord = bFord, bClosed = bFordClosed;
    const bool bReplay = bDrainageReplay, bBefore = bDrainageBefore;
    const float WaterRise = Flood, Shift = FordShift;
    Simulation = UE::Tasks::Launch(
        UE_SOURCE_LOCATION,
        [S, C, E, bBuildFord, bClosed, WaterRise, Shift, bReplay, bBefore] {
            FPrepared Out;
            if (bReplay)
            {
                const auto Before = planetground::simulate(73, 4, 874);
                auto Next = std::make_shared<planet::World>(*Before.world);
                Next->tick();
                const planetground::Snapshot After{Next, 73, planetground::kSimulationVersion, Next->step};
                Out.Snap = bBefore ? Before : After;
                auto Scene = std::make_shared<regionalride::DrainageScene>(regionalride::buildDrainageScene(Before, After, S, bBefore));
                if (Scene->ok()) { Out.Region = Scene->region; Out.Drainage = std::move(Scene); }
                else Out.Region.error = Scene->error;
                return Out;
            }
            Out.Snap = planetground::simulate(S.seed, S.depth, S.step);
            Out.Region = globeentry::regionAt(Out.Snap, S, C, E);
            if (bBuildFord && Out.Region.ok())
                Out.Ford = globeentry::buildFord(Out.Region, bClosed, WaterRise, Shift);
            return Out;
        },
        UE::Tasks::ETaskPriority::BackgroundNormal);
}

void AGlobeEntryRegion::EndPlay(const EEndPlayReason::Type Reason)
{
    // Running tasks own copies of what they read; their results are dropped.
    Simulation = {};
    FarBuild = {};
    if (WaterActor)
        WaterActor->Destroy();
    Super::EndPlay(Reason);
}

void AGlobeEntryRegion::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (Simulation.IsValid() && Simulation.IsCompleted())
    {
        FPrepared Done = Simulation.GetResult();
        Simulation = {};
        Finish(MoveTemp(Done), FPlatformTime::Seconds() - SimulationStart);
    }
    UpdateFar();
}

void AGlobeEntryRegion::Finish(FPrepared Prepared, double Seconds)
{
    UGlobeEntryFeature* Feature = GlobeEntryFeatureOf(GetWorld());
    const bool bClient = GetNetMode() == NM_Client;
    const uint64 MyWorld = uint64(planetground::digest(Prepared.Snap));
    const uint64 MyRegion = Prepared.Region.ok() ? uint64(globeentry::digest(Prepared.Region)) : 0;
    UE_LOG(LogTemp, Display,
           TEXT("GlobeEntry snapshot seed %u depth %d step %d radius %.0f m relief %.2f world %016llx region cell %d edge %d (%016llx) in %.0f ms on %s"),
           Seed, Depth, Step, RadiusMetres, Relief, MyWorld, Cell, Edge, MyRegion, Seconds * 1000, bClient ? TEXT("client") : TEXT("server"));
    if (!Feature)
        return;
    if (!Prepared.Region.ok())
        return Feature->Refuse(FString::Printf(TEXT("no region: %s"), UTF8_TO_TCHAR(Prepared.Region.error.c_str())));
    if (bClient && (MyWorld != WorldDigest || MyRegion != RegionDigest))
    {
        UE_LOG(LogTemp, Error,
               TEXT("GlobeEntry desync: this client has world %016llx region %016llx but the server has %016llx and %016llx. Refusing the region; ")
                   TEXT("server and clients must share a platform until the simulation is deterministic."),
               MyWorld, MyRegion, WorldDigest, RegionDigest);
        return Feature->Refuse(TEXT("desync"));
    }
    if (bDrainageReplay && (!Prepared.Drainage || Prepared.Drainage->digest != DrainageDigest))
        return Feature->Refuse(TEXT("drainage replay desync"));
    const auto& Carved = Prepared.Ford.ground;
    if (bFord && (!Carved || FordDigest == 0))
        return Feature->Refuse(FString::Printf(TEXT("ford unavailable: %s"), UTF8_TO_TCHAR(Prepared.Ford.error.c_str())));
    if (Carved && bClient && uint64(stream::digest(*Carved)) != FordDigest)
        return Feature->Refuse(TEXT("ford desync"));
    if (Carved)
    {
        UE_LOG(LogTemp, Display, TEXT("GlobeEntry ford: %s, flood %.0f cm, digest %016llx on %s"),
               Carved->design().fordClosed ? TEXT("closed") : TEXT("open"), Flood, FordDigest, bClient ? TEXT("client") : TEXT("server"));
        if (Far)
        {
            WaterActor = GetWorld()->SpawnActor<AStreamWater>(AStreamWater::StaticClass(), FTransform::Identity);
            if (WaterActor)
                WaterActor->Build(Carved, Prepared.Ford.field);
        }
    }
    const globeentry::Region& R = Prepared.Region;
    if (bDrainageReplay)
    {
        UE_LOG(LogTemp, Display, TEXT("Drainage replay step %d: source 384, %s, %d old reaches, %d active reaches; digest %016llx"),
               Step, bDrainageBefore ? TEXT("before quake") : TEXT("after quake"),
               int32(Prepared.Drainage->ground->Abandoned.size()), int32(Prepared.Drainage->ground->Active.size()),
               static_cast<unsigned long long>(DrainageDigest));
    }
    else
    {
        UE_LOG(LogTemp, Display,
           TEXT("GlobeEntry region: cell %d (%.0f m, %.1f C, rain %.3f, %d upstream cells, drains to %d) on the edge from face %d to face %d; ")
               TEXT("starts (%.0f, %.0f, %.0f) and (%.0f, %.0f, %.0f); route x %.0f to %.0f"),
           R.cell, R.elevation, R.temperature, R.rain, R.area, R.down, R.faces.a, R.faces.b, R.starts[0].x, R.starts[0].y, R.starts[0].z,
           R.starts[1].x, R.starts[1].y, R.starts[1].z, R.routeFrom, R.routeTo);
    }
    Feature->Install(MoveTemp(Prepared.Region), Carved, MoveTemp(Prepared.Drainage));
}

void AGlobeEntryRegion::UpdateFar()
{
    if (!Far)
        return;
    const UGlobeEntryFeature* Feature = GlobeEntryFeatureOf(GetWorld());
    if (!Feature || !Feature->IsReady())
        return;
    if (FarBuild.IsValid())
    {
        if (!FarBuild.IsCompleted())
            return;
        const globeentry::Far& Built = FarBuild.GetResult();
        TArray<FVector> Vertices, Normals;
        TArray<int32> Triangles;
        TArray<FColor> Colours;
        GroundStreamingMesh::ToSection(Built.mesh, Vertices, Triangles, Normals, Colours);
        Far->CreateMeshSection(0, Vertices, Triangles, Normals, TArray<FVector2D>(), Colours, TArray<FProcMeshTangent>(), false);
        if (Paint)
            Far->SetMaterial(0, Paint);
        FarCentre = FVector2D(Built.cx, Built.cy);
        bHaveFar = true;
        UE_LOG(LogTemp, Display, TEXT("GlobeEntry far field around (%.0f, %.0f): %d triangles"), FarCentre.X, FarCentre.Y, Vertices.Num() / 3);
        FarBuild = {}; // Frees Built.
    }
    // Follow this player's horse, or the region's centre before it has one.
    FVector2D Viewer = FVector2D::ZeroVector;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        if (It->IsLocallyControlled())
        {
            const UGlobeEntryRider* Rider = It->FindComponentByClass<UGlobeEntryRider>();
            if (Rider && Rider->bPlaced)
                Viewer = FVector2D(It->GetActorLocation());
            break;
        }
    if (bHaveFar && FVector2D::Distance(Viewer, FarCentre) < GlobeEntryFarRecentre)
        return;
    const double CX = FMath::RoundToDouble(Viewer.X / GlobeEntryFarSnap) * GlobeEntryFarSnap;
    const double CY = FMath::RoundToDouble(Viewer.Y / GlobeEntryFarSnap) * GlobeEntryFarSnap;
    std::shared_ptr<const globeentry::ChartGround> Ground = Feature->GetRegion().ground;
    globeentry::FarSpec Spec;
    if (const stream::Ground* Carved = Feature->GetFord())
        Spec.sink = FMath::Max(Spec.sink, Ground->broadHeight(0, 0) - Carved->lowestBed() + 250);
    FarBuild = UE::Tasks::Launch(
        UE_SOURCE_LOCATION, [Ground, CX, CY, Spec] { return globeentry::farField(*Ground, CX, CY, Spec); }, UE::Tasks::ETaskPriority::BackgroundLow);
}

// ---------------------------------------------------------------------------------------------
// Per-horse placement.

UGlobeEntryRider::UGlobeEntryRider()
{
    SetIsReplicatedByDefault(true);
    PrimaryComponentTick.bCanEverTick = true;
}

void UGlobeEntryRider::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UGlobeEntryRider, Slot);
    DOREPLIFETIME(UGlobeEntryRider, ReservationRevision);
    DOREPLIFETIME(UGlobeEntryRider, bPlaced);
}

void UGlobeEntryRider::ServerGroundReady_Implementation(int32 ReadySlot, uint32 ReadyRevision)
{
    if (Slot != INDEX_NONE && Slot == ReadySlot && ReservationRevision == ReadyRevision &&
        !bPlaced && GetWorld()->GetTimeSeconds() < ReservationExpires)
        bClientReady = true;
}

void UGlobeEntryRider::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    const UGlobeEntryFeature* Feature = GlobeEntryFeatureOf(GetWorld());
    const AGroundStreaming* Ground = AGroundStreaming::Find(GetWorld());
    const streaming::Streamer* Stream = Ground ? Ground->Streamer() : nullptr;
    if (!Horse || bArrived || !Feature || !Feature->IsReady())
        return;
    if (Horse->HasAuthority() && !bPlaced)
    {
        const double Now = GetWorld()->GetTimeSeconds();
        const auto* Start = GlobeEntryArt::StartFor(Feature->GetRegion(), Slot);
        if (Start && (Now >= ReservationExpires || (bClientReady && GlobeEntryStartOccupied(*GetWorld(), *Horse, *Start))))
        {
            Slot = INDEX_NONE;
            bClientReady = false;
            NextReservationTry = Now + (Now >= ReservationExpires ? 1.0 : GlobeEntryStartRetry);
        }
        if (Slot == INDEX_NONE && Now >= NextReservationTry)
        {
            NextReservationTry = Now + GlobeEntryStartRetry;
            Slot = Feature->AvailableStart(*Horse);
            if (Slot != INDEX_NONE)
            {
                ++ReservationRevision;
                ReservationExpires = Now + GlobeEntryStartLease;
                bLoggedWaiting = false;
            }
            else if (!bLoggedWaiting)
            {
                UE_LOG(LogTemp, Display, TEXT("GlobeEntry: %s waits in Entry for a free start"), *Horse->GetName());
                bLoggedWaiting = true;
            }
        }
    }
    const globeentry::Start* Reserved = GlobeEntryArt::StartFor(Feature->GetRegion(), Slot);
    if (!Reserved || !Stream)
        return;
    const globeentry::Start& Start = *Reserved;
    if (bPlaced)
    {
        // bPlaced can reach a client a frame before the move does. Keep the start streamed (see the
        // feature's anchors) until this peer sees the horse there, or the tiles could go first.
        bArrived = FVector2D::Distance(FVector2D(Horse->GetActorLocation()), FVector2D(Start.x, Start.y)) < 300;
        return;
    }
    const streaming::TileState* Tile = Stream->tile(streaming::tileAt(Stream->field(), Start.x, Start.y));
    if (!Tile || !Tile->hasCollision)
        return;
    if (!Horse->HasAuthority())
    {
        // The owning client reports once it has collision at the start.
        if (Horse->IsLocallyControlled() && ReservationRevision &&
            (ReportedSlot != Slot || ReportedRevision != ReservationRevision))
        {
            ReportedSlot = Slot;
            ReportedRevision = ReservationRevision;
            ServerGroundReady(Slot, ReservationRevision);
        }
        return;
    }
    // A listen server's own horse, or one no remote player controls, needs no report.
    if (const AController* Controller = Horse->GetController(); Controller && (!Controller->IsPlayerController() || Controller->IsLocalController()))
        bClientReady = true;
    if (!bClientReady || GlobeEntryStartOccupied(*GetWorld(), *Horse, Start))
        return;
    const float Half = Horse->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    const FRotator Facing(0, Start.yaw, 0);
    Horse->SetActorLocationAndRotation(FVector(Start.x, Start.y, Start.z + Half + 5), Facing, false, nullptr, ETeleportType::TeleportPhysics);
    Horse->GetCharacterMovement()->Velocity = FVector::ZeroVector;
    if (AController* Controller = Horse->GetController())
    {
        Controller->SetControlRotation(Facing);
        // A remote client's next move would overwrite the server's control rotation.
        if (APlayerController* PC = Cast<APlayerController>(Controller))
            PC->ClientSetRotation(Facing, true);
    }
    bPlaced = true;
    UE_LOG(LogTemp, Display, TEXT("GlobeEntry: %s takes start %d at (%.0f, %.0f, %.0f)"), *Horse->GetName(), Slot, Start.x, Start.y, Start.z);
}

// ---------------------------------------------------------------------------------------------
// The feature.

void UGlobeEntryFeature::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    // Initialize runs on every peer before any actor begins play, so the streaming actor finds the
    // source in place and waits for the region instead of streaming the course.
    UGroundStreamingFeature* Streaming = Collection.InitializeDependency<UGroundStreamingFeature>();
    if (!Streaming)
    {
        UE_LOG(LogTemp, Warning, TEXT("GlobeEntry needs -PastureFeatures=GroundStreaming as well"));
        return;
    }
    FGroundStreamingSource Source;
    FString FeatureList;
    FParse::Value(FCommandLine::Get(), TEXT("PastureFeatures="), FeatureList, false);
    const bool bDressing = IsListed(FeatureList, TEXT("PineCorridor")) || IsListed(FeatureList, TEXT("StreamBanks"));
    bWantsDressing = bDressing;
    Source.ApplyTile = [this](streaming::TileKey Key, const genfield::Field& Field) { ApplyDressing(Key, Field); };
    Source.RetireTile = [this](streaming::TileKey Key) { RetireDressing(Key); };
    if (bDressing)
    {
        Source.SuppressBoulders = [this]() { return Ford != nullptr; };
    }
    Source.Field = [this](genfield::Field& Out) {
        if (!IsReady())
            return false;
        Out = StreamField;
        return true;
    };
    Source.Tune = [](streaming::Config& Config) { globeentry::tune(Config); };
    // Keep the start of every horse still waiting to be placed streamed, on the server and on
    // clients, so it is ready when the horse arrives.
    Source.Anchors = [this](std::vector<streaming::Rider>& Riders) {
        if (!IsReady())
            return;
        for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
            if (const UGlobeEntryRider* Rider = It->FindComponentByClass<UGlobeEntryRider>(); Rider && !Rider->HasArrived())
                if (const globeentry::Start* S = GlobeEntryArt::StartFor(Region, Rider->Slot))
                    Riders.push_back({GlobeEntryAnchorId + uint32(Rider->Slot), S->x, S->y, 0, 0});
    };
    Streaming->SetSource(MoveTemp(Source));
}

void UGlobeEntryFeature::Deinitialize()
{
    if (UGroundStreamingFeature* Streaming = GetWorld() ? GetWorld()->GetSubsystem<UGroundStreamingFeature>() : nullptr)
        Streaming->SetSource(FGroundStreamingSource());
    if (CorridorTiles) CorridorTiles->Destroy();
    if (BankTiles) BankTiles->Destroy();
    if (DrainageWater) DrainageWater->Destroy();
    Super::Deinitialize();
}

void UGlobeEntryFeature::ApplyDressing(streaming::TileKey Key, const genfield::Field& Field)
{
    if (Drainage)
    {
        if (GetWorld()->GetNetMode() != NM_DedicatedServer)
        {
            if (!DrainageWater) DrainageWater = GetWorld()->SpawnActor<ADrainageWater>();
            if (DrainageWater) DrainageWater->Apply(*Drainage->ground, Field, {Key.x, Key.y});
        }
        return;
    }
    if (!bWantsDressing) return;
    if (!bDressingAttempted)
    {
        bDressingAttempted = true;
        if (!Ford || !GetWorld())
        {
            UE_LOG(LogTemp, Warning, TEXT("Regional dressing needs -GlobeFord; no corridor or banks were built"));
            return;
        }
        FString List;
        FParse::Value(FCommandLine::Get(), TEXT("PastureFeatures="), List, false);
        const auto Navigation = IsListed(List, TEXT("RegionalNavigation")) ? regionalnavigation::plan(Region, Ford.get()) : regionalnavigation::Plan{};
        std::vector<biome::Override> Extra = regionalnavigation::reservations(Navigation, Field.layout);
        banks::Preset Preset = banks::bankPreset();
        Preset.pebbles = StreamBanksArt::PebblesFromCommandLine(FCommandLine::Get());
        if (Navigation.valid)
        {
            Preset.keepOuts.push_back({Navigation.mill.x, Navigation.mill.y, regionalnavigation::kMillRadius + 100});
            Preset.keepOuts.push_back({Navigation.board.x, Navigation.board.y, regionalnavigation::kBoardRadius + 80});
        }
        if (IsListed(List, TEXT("StreamBanks")))
        {
            stream::Built Built;
            Built.ground = Ford;
            Built.field = Field;
            BankTiles = AStreamBanks::CreateStreamed(*GetWorld(), Built, Preset);
            if (BankTiles)
            {
                biome::Recipe Reservations;
                Reservations.overrides = std::move(Extra);
                Extra = banks::reserveBanks(std::move(Reservations), Field.layout, Preset, BankTiles->StreamedStones()).overrides;
            }
        }
        if (IsListed(List, TEXT("PineCorridor")))
        {
            CorridorTiles = GetWorld()->SpawnActor<APineCorridorTiles>();
            if (CorridorTiles)
                CorridorTiles->Configure(corridor::regionalRecipe(Field, *Ford, Extra));
        }
    }
    const genfield::PatchId Patch{Key.x, Key.y};
    if (BankTiles) BankTiles->ApplyStreamedTile(Patch);
    if (CorridorTiles) CorridorTiles->Request(Field, Patch);
}

void UGlobeEntryFeature::RetireDressing(streaming::TileKey Key)
{
    const genfield::PatchId Patch{Key.x, Key.y};
    if (DrainageWater) DrainageWater->Retire(Patch);
    if (BankTiles) BankTiles->RetireStreamedTile(Patch);
    if (CorridorTiles) CorridorTiles->Retire(Patch);
}

void UGlobeEntryFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_Client)
        return;
    FActorSpawnParameters Params;
    Params.bDeferConstruction = true;
    auto* Spawned = World.SpawnActor<AGlobeEntryRegion>(AGlobeEntryRegion::StaticClass(), FTransform::Identity, Params);
    if (!Spawned)
        return;
    Spawned->Configure(GlobeEntryArt::FromCommandLine(FCommandLine::Get()));
    Spawned->FinishSpawning(FTransform::Identity);
}

void UGlobeEntryFeature::HorseReady(AHorseRunner& Horse)
{
    AddReplicatedComponent<UGlobeEntryRider>(Horse);
}

int32 UGlobeEntryFeature::AvailableStart(const AHorseRunner& Arriving) const
{
    TBitArray<> Reserved(false, int32(Region.starts.size()));
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        if (const UGlobeEntryRider* Rider = It->FindComponentByClass<UGlobeEntryRider>(); Rider && Reserved.IsValidIndex(Rider->Slot))
            Reserved[Rider->Slot] = true;
    for (int32 Slot = 0; Slot < Reserved.Num(); ++Slot)
        if (!Reserved[Slot] && !GlobeEntryStartOccupied(*GetWorld(), Arriving, Region.starts[size_t(Slot)]))
            return Slot;
    return INDEX_NONE;
}

void UGlobeEntryFeature::Install(globeentry::Region InRegion, std::shared_ptr<const stream::Ground> InFord,
                                 std::shared_ptr<const regionalride::DrainageScene> InDrainage)
{
    Region = MoveTemp(InRegion);
    Ford = MoveTemp(InFord);
    Drainage = MoveTemp(InDrainage);
    StreamField = Drainage ? Drainage->field : globeentry::fieldWithFord(Region, Ford);
    bRefused = false;
}

void UGlobeEntryFeature::Refuse(const FString& Why)
{
    Region = {};
    Ford.reset();
    Drainage.reset();
    StreamField = {};
    Region.error = TCHAR_TO_UTF8(*Why);
    bRefused = true;
    UE_LOG(LogTemp, Warning, TEXT("GlobeEntry refused on this peer (%s): its ground will not stream"), *Why);
}

void UGlobeEntryFeature::LogReadout(const FVector& World) const
{
    if (!IsReady())
    {
        UE_LOG(LogTemp, Display, TEXT("GlobeEntry readout: no region yet%s"), bRefused ? TEXT(" (refused)") : TEXT(""));
        return;
    }
    const globeentry::Region& R = Region;
    const planetground::Readout P = R.ground->readout(World.X, World.Y);
    const genfield::Field& Field = StreamField;
    const genfield::Sample S = genfield::sample(Field, World.X, World.Y);
    const streaming::TileKey Key = streaming::tileAt(Field, World.X, World.Y);
    int32 Level = -1;
    bool bCollision = false;
    if (const AGroundStreaming* Ground = AGroundStreaming::Find(GetWorld()); Ground && Ground->Streamer())
        if (const streaming::TileState* T = Ground->Streamer()->tile(Key))
            Level = T->level, bCollision = T->hasCollision;
    const int32 Down = P.cell >= 0 ? R.ground->snapshot().world->cells[size_t(P.cell)].down : -1;
    UE_LOG(LogTemp, Display,
           TEXT("GlobeEntry readout at %.0f %.0f: seed %u step %d region cell %d edge %d | face %d u %.7f v %.7f cell %d drains to %d, %.1f m, %.1f C, ")
               TEXT("rain %.3f, soil %.2f, groundwater %.2f, sediment %.0f, relief %.1f cm | tile %lld,%lld detail %d collision %d | ")
               TEXT("Z %.1f, soil %.2f, wetness %.2f, exclusion %.2f, path %.2f"),
           World.X, World.Y, R.settings.seed, R.settings.step, R.cell, R.edge, P.surface.face, P.surface.u, P.surface.v, P.cell, Down,
           P.elevation, P.temperature, P.meanRain, P.soil, P.groundwater, P.sediment, P.relief, static_cast<long long>(Key.x),
           static_cast<long long>(Key.y), Level, bCollision ? 1 : 0, S.height, S.soil, S.wetness, S.exclusion, S.path);
}

namespace
{
// GlobeEntry.Readout [X Y]: the sampled point under the first local pawn, or at X Y.
FAutoConsoleCommandWithWorldAndArgs GGlobeEntryReadout(
    TEXT("GlobeEntry.Readout"), TEXT("Logs the globe region, the planet and the streamed tile under your horse, or at X Y."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
        const UGlobeEntryFeature* Feature = GlobeEntryFeatureOf(World);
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
