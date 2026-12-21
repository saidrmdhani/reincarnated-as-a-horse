#include "Features/Shallows/ShallowsActor.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/PlanetGround/PlanetGroundActor.h"
#include "Features/TidalCoast/TidalCoastActor.h"
#include "Foundation/LowPolyMesh.h"
#include "GameFramework/PlayerController.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "ProceduralMeshComponent.h"

namespace
{
uint64 ShallowsSettingsKey(const shallows::Settings& S)
{
    uint64 H = genfield::mix(S.seed ^ 0x5A11ull);
    for (double V : {S.climate.warmth, S.climate.light, S.life.vigour})
        H = genfield::mix(H ^ uint64(std::llround(V * 1e6)));
    H = genfield::mix(H ^ uint64(S.life.inhabited));
    for (const auto& [X, Y] : S.life.barren)
        H = genfield::mix(H ^ (uint64(uint32(X)) << 32 | uint32(Y)));
    return H;
}
} // namespace

// ---------------------------------------------------------------------------------------------

ShallowsArt::FRequest ShallowsArt::FromCommandLine(const TCHAR* CommandLine)
{
    FRequest Out;
    FParse::Value(CommandLine, TEXT("ShallowsSeed="), Out.Seed);
    FParse::Value(CommandLine, TEXT("ShallowsWarmth="), Out.Warmth);
    if (Out.Warmth >= 0)
        Out.Warmth = FMath::Clamp(Out.Warmth, 0.f, 1.f);
    Out.bUninhabited = FParse::Param(CommandLine, TEXT("ShallowsUninhabited"));
    FString List;
    if (FParse::Value(CommandLine, TEXT("ShallowsBarren="), List, false))
    {
        TArray<FString> Pairs;
        List.ParseIntoArray(Pairs, TEXT(";"));
        for (const FString& Pair : Pairs)
        {
            FString X, Y;
            if (Pair.Split(TEXT(","), &X, &Y) && X.IsNumeric() && Y.IsNumeric())
                Out.Barren.AddUnique(FIntPoint(FCString::Atoi(*X), FCString::Atoi(*Y)));
            else
                UE_LOG(LogTemp, Warning, TEXT("Shallows: ignoring -ShallowsBarren entry '%s'; use X,Y[;X,Y...]"), *Pair);
        }
    }
    return Out;
}

shallows::Settings ShallowsArt::SettingsFor(const FRequest& Request, uint64 FieldSeed, const coast::Ground& Coast, const UWorld* World)
{
    shallows::Settings S;
    S.seed = Request.Seed ? uint64(Request.Seed) : FieldSeed;
    const UPlanetGroundFeature* Planet = World ? World->GetSubsystem<UPlanetGroundFeature>() : nullptr;
    if (Planet && Planet->IsReady() && Coast.site().source == "planet")
    {
        const planet::World& W = *Planet->GetSnapshot().world;
        const planet::Cell& Cell = W.cells[size_t(W.grid.nearest(Coast.site().point))];
        S.climate.warmth = shallows::warmthOf(Cell.temp);
        S.climate.source = "planet";
        // A seed whose simulation never grew a plant anywhere has no life to place.
        bool bAny = false;
        for (const planet::Cell& C : W.cells)
            bAny |= C.plants > 0;
        S.life.inhabited = bAny;
    }
    if (Request.Warmth >= 0)
        S.climate.warmth = Request.Warmth, S.climate.source = "requested";
    if (Request.bUninhabited)
        S.life.inhabited = false;
    for (const FIntPoint& P : Request.Barren)
        S.life.barren.push_back({P.X, P.Y});
    return S;
}

FName ShallowsArt::TrunkName(uint64 Id) { return FName(*FString::Printf(TEXT("ShallowsTrunk_%016llx"), (unsigned long long)Id)); }

// ---------------------------------------------------------------------------------------------

AShallows::AShallows()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickInterval = 0.1f;
    USceneComponent* Origin = CreateDefaultSubobject<USceneComponent>(TEXT("Origin"));
    Origin->SetMobility(EComponentMobility::Static); // So the static trunks can attach to it.
    SetRootComponent(Origin);
}

void AShallows::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(AShallows, Seed, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AShallows, Warmth, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AShallows, bUninhabited, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AShallows, Barren, COND_InitialOnly);
    DOREPLIFETIME(AShallows, ServerPlanned);
}

AShallows* AShallows::Find(const UWorld* World)
{
    if (!World)
        return nullptr;
    TActorIterator<AShallows> It(const_cast<UWorld*>(World));
    return It ? *It : nullptr;
}

void AShallows::Configure(const ShallowsArt::FRequest& Request)
{
    Seed = Request.Seed, Warmth = Request.Warmth, bUninhabited = Request.bUninhabited, Barren = Request.Barren;
    bHasRequest = true;
}

ShallowsArt::FRequest AShallows::GetRequest() const
{
    ShallowsArt::FRequest R;
    R.Seed = Seed, R.Warmth = Warmth, R.bUninhabited = bUninhabited, R.Barren = Barren;
    return R;
}

void AShallows::Publish(const FShallowsPlanned& Planned) { ServerPlanned = Planned; }

void AShallows::OnRep_Request() { bHasRequest = true; }

void AShallows::BeginPlay()
{
    Super::BeginPlay();
    // A client has its initial replicated values by now. A request equal to the defaults (no
    // -Shallows flags) never calls OnRep_Request, so it counts as arrived here.
    bHasRequest = true;
}

void AShallows::OnRep_Planned()
{
    if (UShallowsFeature* Feature = GetWorld() ? GetWorld()->GetSubsystem<UShallowsFeature>() : nullptr)
        Feature->PlannedArrived(ServerPlanned);
}

void AShallows::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    // The request replicates with the actor's first bunch; a server has it from Configure.
    bHasRequest |= HasAuthority() || HasActorBegunPlay();
    if (UShallowsFeature* Feature = GetWorld()->GetSubsystem<UShallowsFeature>())
        Feature->Pump(*this);
}

void AShallows::ClearTrunks()
{
    for (UCapsuleComponent* Trunk : Trunks)
        if (Trunk)
        {
            // Free the name first: a replan reuses the same ids, and so the same names.
            Trunk->Rename(nullptr, nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
            Trunk->DestroyComponent();
        }
    Trunks.Reset();
}

void AShallows::BuildTrunks(const std::vector<shallows::PatchPlan>& Plans)
{
    ClearTrunks();
    for (const shallows::PatchPlan& P : Plans)
        for (const shallows::Colony& C : P.colonies)
        {
            if (!shallows::hasTrunk(C.kind))
                continue;
            // The trunk's foot: a mangrove's stilt roots and a palm's bole up to head height. A
            // leaning palm leans less than 30 degrees, so an upright capsule covers its foot.
            const bool bMangrove = C.kind == shallows::Kind::Mangrove;
            const float Radius = float((bMangrove ? 0.4 : 0.12) * C.radius);
            const float HalfHeight = FMath::Max(Radius + 1.f, 110.f);
            auto* Capsule = NewObject<UCapsuleComponent>(this, ShallowsArt::TrunkName(C.id));
            Capsule->InitCapsuleSize(Radius, HalfHeight);
            Capsule->SetMobility(EComponentMobility::Static);
            Capsule->SetupAttachment(GetRootComponent());
            Capsule->SetRelativeLocation(FVector(C.x, C.y, C.z + HalfHeight - 10));
            Capsule->SetCollisionProfileName(TEXT("BlockAll"));
            Capsule->SetGenerateOverlapEvents(false);
            // The gameplay camera passes trunks instead of snapping in front of the horse.
            Capsule->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
            Capsule->CanCharacterStepUpOn = ECB_No;
            Capsule->SetNetAddressable();
            Capsule->SetHiddenInGame(true);
            Capsule->RegisterComponent();
            Trunks.Add(Capsule);
        }
}

bool AShallows::IsTrunk(const UPrimitiveComponent* Component) const
{
    for (const UCapsuleComponent* Trunk : Trunks)
        if (Trunk == Component)
            return true;
    return false;
}

// ---------------------------------------------------------------------------------------------

AShallowsKit::AShallowsKit()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickInterval = 0.2f;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Origin")));
}

const shallows::PatchPlan* AShallowsKit::PlanOf(int32 Px, int32 Py) const
{
    if (!Plans || !Coast)
        return nullptr;
    const int32 Index = Py * Coast->layout().patchesX + Px;
    return Index >= 0 && Index < int32(Plans->size()) ? &(*Plans)[size_t(Index)] : nullptr;
}

void AShallowsKit::Build(std::shared_ptr<const coast::Ground> InCoast, std::shared_ptr<const std::vector<shallows::PatchPlan>> InPlans)
{
    for (UProceduralMeshComponent* Mesh : Meshes)
        if (Mesh)
        {
            Mesh->Rename(nullptr, nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
            Mesh->DestroyComponent();
        }
    Meshes.Reset();
    Patches.Reset();
    FloatZ.Reset();
    Coast = MoveTemp(InCoast);
    Plans = MoveTemp(InPlans);
    if (!Coast || !Plans)
        return;
    const genfield::Layout& L = Coast->layout();
    Ring = std::make_unique<shallows::Ring>(L);
    Patches.SetNum(L.patchesX * L.patchesY);
    for (int32 I = 0; I < Patches.Num(); ++I)
    {
        auto* Mesh = NewObject<UProceduralMeshComponent>(this, FName(*FString::Printf(TEXT("ShallowsPatch_%d"), I)));
        Mesh->SetupAttachment(GetRootComponent());
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->bUseAsyncCooking = false;
        Mesh->RegisterComponent();
        Meshes.Add(Mesh);
        Patches[I].Mesh = Mesh;
    }
    LastStep = -1;
    // Until a viewer exists, show the field as from its landward entry.
    const coast::P2 Entry = Coast->entry();
    View(FVector(Entry.x, Entry.y, 0));
}

void AShallowsKit::View(const FVector& From)
{
    if (!Ring)
        return;
    for (const auto& [Px, Py] : Ring->update(From.X, From.Y))
        Rebuild(Px, Py);
}

void AShallowsKit::Rebuild(int32 Px, int32 Py)
{
    const shallows::PatchPlan* Plan = PlanOf(Px, Py);
    if (!Plan)
        return;
    FPatch& P = Patches[Py * Coast->layout().patchesX + Px];
    ++Rebuilds;
    P.Detail = Ring->at(Px, Py);
    // Start from nothing: what this patch showed before goes, ids and all.
    for (int32 Id : {0, 1})
        P.Mesh->ClearMeshSection(Id);
    for (const uint64 Id : P.Ids)
        FloatZ.Remove(Id);
    P.Ids.Reset();
    P.Floating.Reset();
    lowpoly::Shape Rooted;
    for (int32 K = 0; K < int32(Plan->colonies.size()); ++K)
    {
        const shallows::Colony& C = Plan->colonies[size_t(K)];
        if (shallows::niche(C.kind).anchor == shallows::Anchor::Floating)
        {
            if (P.Detail == shallows::Detail::Near)
                P.Floating.Add(K), P.Ids.Add(C.id);
            continue;
        }
        const size_t Before = Rooted.size();
        shallows::shape(Rooted, C, C.z, P.Detail);
        if (Rooted.size() > Before)
            P.Ids.Add(C.id);
    }
    P.Triangles = int32(Rooted.size() / 3);
    if (FApp::CanEverRender() && !Rooted.empty())
        LowPolyMesh::AddSection(*P.Mesh, 0, Rooted, LowPolyMesh::Paint());
    Float(Px, Py);
}

void AShallowsKit::Float(int32 Px, int32 Py)
{
    const shallows::PatchPlan* Plan = PlanOf(Px, Py);
    if (!Plan)
        return;
    FPatch& P = Patches[Py * Coast->layout().patchesX + Px];
    lowpoly::Shape Shape;
    for (const int32 K : P.Floating)
    {
        const shallows::Colony& C = Plan->colonies[size_t(K)];
        const double Z = shallows::shownZ(*Coast, C, FMath::Max(LastStep, 0));
        FloatZ.Add(C.id, Z);
        shallows::shape(Shape, C, Z, shallows::Detail::Near);
    }
    P.FloatTriangles = int32(Shape.size() / 3);
    if (FApp::CanEverRender())
    {
        if (Shape.empty())
            P.Mesh->ClearMeshSection(1);
        else
            LowPolyMesh::AddSection(*P.Mesh, 1, Shape, LowPolyMesh::Paint());
    }
}

void AShallowsKit::Show(int32 Step)
{
    if (Step == LastStep || !Coast)
        return;
    LastStep = Step;
    for (int32 Py = 0; Py < Coast->layout().patchesY; ++Py)
        for (int32 Px = 0; Px < Coast->layout().patchesX; ++Px)
            if (Patches[Py * Coast->layout().patchesX + Px].Floating.Num())
                Float(Px, Py);
}

void AShallowsKit::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    const APlayerController* Viewer = GetWorld()->GetFirstPlayerController();
    if (!Viewer)
        return;
    if (Viewer->PlayerCameraManager)
        View(Viewer->PlayerCameraManager->GetCameraLocation());
    else if (const APawn* Pawn = Viewer->GetPawn())
        View(Pawn->GetActorLocation());
}

TArray<uint64> AShallowsKit::ShownIds(int32 Px, int32 Py) const
{
    if (!Coast || Px < 0 || Py < 0 || Px >= Coast->layout().patchesX || Py >= Coast->layout().patchesY)
        return {};
    return Patches[Py * Coast->layout().patchesX + Px].Ids;
}

bool AShallowsKit::IsNear(int32 Px, int32 Py) const
{
    if (!Coast || Px < 0 || Py < 0 || Px >= Coast->layout().patchesX || Py >= Coast->layout().patchesY)
        return false;
    return Patches[Py * Coast->layout().patchesX + Px].Detail == shallows::Detail::Near;
}

int32 AShallowsKit::TriangleCount() const
{
    int32 N = 0;
    for (const FPatch& P : Patches)
        N += P.Triangles + P.FloatTriangles;
    return N;
}

// ---------------------------------------------------------------------------------------------

void UShallowsFeature::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    FString List;
    FParse::Value(FCommandLine::Get(), TEXT("PastureFeatures="), List, false);
    if (!IsListed(List, TEXT("TidalCoast")))
    {
        bEnabled = false;
        UE_LOG(LogTemp, Error, TEXT("Shallows grows on TidalCoast's coast: add -PastureFeatures=GenerationField,TidalCoast,Shallows. Shallows stays off."));
        return;
    }
    // The coast first, so its field source is in place before anything reads it.
    Collection.InitializeDependency<UTidalCoastFeature>();
}

void UShallowsFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    bServer = World.GetNetMode() != NM_Client;
    if (!bServer || !bEnabled)
        return;
    FActorSpawnParameters Params;
    Params.bDeferConstruction = true;
    auto* Spawned = World.SpawnActor<AShallows>(AShallows::StaticClass(), FTransform::Identity, Params);
    if (!Spawned)
        return;
    Spawned->Configure(ShallowsArt::FromCommandLine(FCommandLine::Get()));
    Definition = Spawned;
    Spawned->FinishSpawning(FTransform::Identity);
}

void UShallowsFeature::Pump(AShallows& InDefinition)
{
    if (!bEnabled || !InDefinition.HasRequest())
        return;
    Definition = &InDefinition;
    const UTidalCoastFeature* CoastFeature = GetWorld()->GetSubsystem<UTidalCoastFeature>();
    const AGenerationField* Field = AGenerationField::Find(GetWorld());
    if (!CoastFeature || !Field || !CoastFeature->IsReady())
        return;
    // The coast's owning pointer is the field's ground; the coast feature only lends a raw one.
    const genfield::Field& Def = Field->Definition();
    if (Def.ground.get() != static_cast<const genfield::Ground*>(CoastFeature->GetCoast()))
        return;
    std::shared_ptr<const coast::Ground> Coast = std::static_pointer_cast<const coast::Ground>(Def.ground);
    // With PlanetGround listed, wait for its climate rather than plan the authored one first.
    if (const UPlanetGroundFeature* Planet = GetWorld()->GetSubsystem<UPlanetGroundFeature>(); Planet && !Planet->IsReady())
        return;
    const shallows::Settings& Next = SettingsNow(InDefinition, Coast, Def.seed);
    const uint64 Key = ShallowsSettingsKey(Next);
    if (Pending && Pending->Task.IsCompleted())
    {
        FPending Done = MoveTemp(*Pending);
        Pending.Reset();
        // Apply only a plan for the coast and settings as they are now; a stale one is dropped.
        if (Done.Coast == Coast && Done.Key == Key)
        {
            Settings = Done.Settings;
            SettingsKey = Done.Key;
            PlannedOn = Coast;
            Apply(InDefinition, MoveTemp(Done.Task.GetResult()));
        }
    }
    if (!Pending && (PlannedOn != Coast || Key != SettingsKey))
    {
        FPending Job;
        Job.Coast = Coast;
        Job.Settings = Next;
        Job.Key = Key;
        Job.Task = UE::Tasks::Launch(
            UE_SOURCE_LOCATION, [Coast, Next] { return shallows::planAll(Coast, Next); }, UE::Tasks::ETaskPriority::BackgroundNormal);
        Pending.Emplace(MoveTemp(Job));
    }
    if (Kit && Plans)
        Kit->Show(CoastFeature->GetStep());
}

const shallows::Settings& UShallowsFeature::SettingsNow(const AShallows& InDefinition, const std::shared_ptr<const coast::Ground>& Coast, uint64 FieldSeed)
{
    const UPlanetGroundFeature* Planet = GetWorld()->GetSubsystem<UPlanetGroundFeature>();
    const void* PlanetWorld = Planet && Planet->IsReady() ? Planet->GetSnapshot().world.get() : nullptr;
    if (CurrentFor != Coast.get() || CurrentPlanet != PlanetWorld)
    {
        // SettingsFor scans the planet's cells: once per coast and snapshot, not every tick.
        Current = ShallowsArt::SettingsFor(InDefinition.GetRequest(), FieldSeed, *Coast, GetWorld());
        CurrentFor = Coast.get(), CurrentPlanet = PlanetWorld;
    }
    return Current;
}

void UShallowsFeature::Apply(AShallows& InDefinition, std::vector<shallows::PatchPlan>&& Result)
{
    Plans = std::make_shared<const std::vector<shallows::PatchPlan>>(MoveTemp(Result));
    Digest = shallows::digest(*Plans);
    Counts = shallows::census(*Plans);
    InDefinition.BuildTrunks(*Plans);
    FString Kinds;
    for (int32 K = 0; K < shallows::kKinds; ++K)
        if (Counts.kinds[size_t(K)])
            Kinds += FString::Printf(TEXT("%s%s %d"), Kinds.IsEmpty() ? TEXT("") : TEXT(", "), UTF8_TO_TCHAR(shallows::name(shallows::Kind(K))),
                                     Counts.kinds[size_t(K)]);
    UE_LOG(LogTemp, Display, TEXT("Shallows built on %s: %d colonies, %d trunks (warmth %.2f %s, %s, %d barren patches), digest %016llx: %s"),
           bServer ? TEXT("server") : TEXT("client"), Counts.total, Counts.trunks, Settings.climate.warmth, UTF8_TO_TCHAR(Settings.climate.source.c_str()),
           Settings.life.inhabited ? TEXT("inhabited") : TEXT("uninhabited"), int32(Settings.life.barren.size()), Digest, *Kinds);
    if (bServer)
    {
        FShallowsPlanned Planned;
        Planned.Digest = Digest, Planned.Colonies = Counts.total, Planned.Trunks = Counts.trunks;
        InDefinition.Publish(Planned);
    }
    else if (ServerPlanned.Digest && ServerPlanned.Digest != Digest)
        UE_LOG(LogTemp, Error, TEXT("Shallows desync: this client %016llx, the server %016llx"), Digest, ServerPlanned.Digest);
    if (GetWorld()->GetNetMode() != NM_DedicatedServer)
    {
        if (!Kit)
            Kit = GetWorld()->SpawnActor<AShallowsKit>(AShallowsKit::StaticClass(), FTransform::Identity);
        if (Kit)
            Kit->Build(PlannedOn, Plans);
    }
}

void UShallowsFeature::PlannedArrived(const FShallowsPlanned& Planned)
{
    ServerPlanned = Planned;
    if (!bServer && Plans && Planned.Digest != Digest)
        UE_LOG(LogTemp, Error, TEXT("Shallows desync: this client %016llx, the server %016llx"), Digest, Planned.Digest);
}

bool UShallowsFeature::DigestsMatch() const
{
    if (bServer)
        return IsReady();
    return IsReady() && ServerPlanned.Digest != 0 && ServerPlanned.Digest == Digest;
}
