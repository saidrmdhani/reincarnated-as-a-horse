#include "Features/WarmRegions/WarmRegionsActor.h"

#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/PlanetGround/PlanetGroundActor.h"
#include "Features/Succession/SuccessionActor.h"
#include "Foundation/LowPolyMesh.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "ProceduralMeshComponent.h"

namespace
{
FString WarmRegionsText(const std::string& S) { return UTF8_TO_TCHAR(S.c_str()); }

// The ledger's moisture anomaly now: the sum of the climate spells covering this season.
double WarmRegionsAnomaly(const succession::Ledger& L)
{
    double Sum = 0;
    for (const succession::Spell& S : L.spells)
        if (S.from <= L.season && L.season < S.to)
            Sum += S.moisture;
    return Sum;
}

// Succession's registry and hooks are process-wide, but PIE can run several worlds in one process.
// Every live feature is listed here; the first registers and the last puts Succession back.
struct FWarmRegionsShared
{
    TArray<TWeakObjectPtr<UWarmRegionsFeature>> Live;
    succession::Registry Saved; // Succession's registry before any warm feature added to it.
};
FWarmRegionsShared& WarmRegionsShared()
{
    static FWarmRegionsShared Shared;
    return Shared;
}
} // namespace

WarmRegionsArt::FStart WarmRegionsArt::FromCommandLine(const TCHAR* CommandLine)
{
    FStart Out;
    int32 Value = 0;
    if (FParse::Value(CommandLine, TEXT("WarmPlanetSeed="), Value) && Value > 0)
        Out.Seed = uint32(Value);
    if (FParse::Value(CommandLine, TEXT("WarmPlanetStep="), Value))
        Out.Step = FMath::Clamp(Value, 61, 2000); // Life begins at step 60.
    return Out;
}

bool WarmRegionsArt::ApplyRide(succession::Settings& Settings, const genfield::Field& Field, const std::shared_ptr<const warm::Ride>& Ride)
{
    if (!Ride || !Ride->matches(Field))
        return false;
    warm::applyTo(Settings, Ride);
    return true;
}

// ---------------------------------------------------------------------------------------------

AWarmRegions::AWarmRegions()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickInterval = 0.2f;
    USceneComponent* Origin = CreateDefaultSubobject<USceneComponent>(TEXT("Origin"));
    Origin->SetMobility(EComponentMobility::Static); // So the static rock solids can attach to it.
    SetRootComponent(Origin);
}

AWarmRegions* AWarmRegions::Find(const UWorld* World)
{
    if (!World)
        return nullptr;
    TActorIterator<AWarmRegions> It(const_cast<UWorld*>(World));
    return It ? *It : nullptr;
}

void AWarmRegions::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AWarmRegions, ServerRide);
    DOREPLIFETIME(AWarmRegions, ServerDigest);
    DOREPLIFETIME(AWarmRegions, ServerLife);
}

UBoxComponent* AWarmRegions::SolidFor(uint64 Id) const
{
    const FName Name(*FString::Printf(TEXT("WarmRegionsRock_%016llx"), (unsigned long long)Id));
    for (UBoxComponent* Box : Solids)
        if (Box && Box->GetFName() == Name)
            return Box;
    return nullptr;
}

void AWarmRegions::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    UWorld* World = GetWorld();
    const UWarmRegionsFeature* Feature = World ? World->GetSubsystem<UWarmRegionsFeature>() : nullptr;
    AGenerationField* Field = AGenerationField::Find(World);
    const ASuccession* Surface = ASuccession::Find(World);
    if (!Feature || !Field || !Field->IsBuilt() || !Surface || !Surface->IsBuilt())
        return;
    std::shared_ptr<const warm::Ride> Ride = Feature->CurrentRide();
    if (!Ride || !Ride->matches(Field->Definition()))
        return;
    const uint32 Season = Surface->CurrentLedger().season;
    if (Ride == BuiltRide && Field->Checksum() == BuiltField && Surface->LifeDigest() == BuiltLife && Season == BuiltSeason)
        return;
    Rebuild(*Field, *Surface, MoveTemp(Ride));
}

void AWarmRegions::Rebuild(const AGenerationField& Field, const ASuccession& Surface, std::shared_ptr<const warm::Ride> Ride)
{
    const genfield::Field& Def = Field.Definition();
    const std::vector<succession::PatchLife>& Lives = Surface.Lives();
    const succession::Ledger& Ledger = Surface.CurrentLedger();
    const double Anomaly = WarmRegionsAnomaly(Ledger);
    std::vector<warm::PatchWarm> Plans;
    for (int64_t Y = 0; Y < Def.layout.patchesY; ++Y)
        for (int64_t X = 0; X < Def.layout.patchesX; ++X)
            Plans.push_back(warm::plan(Def, *Ride, {X, Y}, Lives, Ledger.season, Anomaly));

    // A rebuild: the old pieces go only now, in the same frame the new ones arrive.
    for (UBoxComponent* Old : Solids)
        if (Old)
        {
            Old->Rename(nullptr, nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
            Old->DestroyComponent();
        }
    for (UProceduralMeshComponent* Old : Meshes)
        if (Old)
            Old->DestroyComponent();
    Solids.Reset();
    Meshes.Reset();

    uint64 Digest = genfield::mix(Ride->digest() ^ Plans.size());
    int32 Forms = 0, Springs = 0, Pans = 0, Dunes = 0;
    FString Regions;
    for (const warm::PatchWarm& P : Plans)
    {
        if (!P.ok())
        {
            UE_LOG(LogTemp, Error, TEXT("WarmRegions patch %lld,%lld: %s"), (long long)P.patch.x, (long long)P.patch.y, *WarmRegionsText(P.error));
            continue;
        }
        Digest = genfield::mix(Digest ^ P.digest(Def.seed));
        Forms += int32(P.forms.size()), Springs += int32(P.springs.size()), Pans += int32(P.pans.size()), Dunes += int32(P.dunes.size());
        Regions += FString::Printf(TEXT("%s%s"), Regions.IsEmpty() ? TEXT("") : TEXT(", "), UTF8_TO_TCHAR(warm::regionName(P.region)));
        // Split rocks: horses meet them on every peer. Deterministic names, net-addressable, static.
        for (const biome::Solid& S : P.solids)
        {
            const FName Name(*FString::Printf(TEXT("WarmRegionsRock_%016llx"), (unsigned long long)S.id));
            auto* Box = NewObject<UBoxComponent>(this, Name);
            Box->InitBoxExtent(FVector(S.body.ex, S.body.ey, S.body.ez));
            Box->SetMobility(EComponentMobility::Static);
            Box->SetupAttachment(GetRootComponent());
            Box->SetRelativeLocationAndRotation(FVector(S.body.x, S.body.y, S.body.z), FRotator(0, S.body.yaw, 0));
            Box->SetCollisionProfileName(TEXT("BlockAll"));
            Box->SetGenerateOverlapEvents(false);
            Box->CanCharacterStepUpOn = ECB_No;
            Box->SetNetAddressable();
            Box->SetHiddenInGame(true);
            Box->RegisterComponent();
            Solids.Add(Box);
        }
    }

    const bool bRenders = GetNetMode() != NM_DedicatedServer && FApp::CanEverRender();
    int32 Triangles = 0;
    if (bRenders)
    {
        UMaterialInterface* Paint = LowPolyMesh::Paint();
        const succession::Registry& Registry = SuccessionArt::Registry();
        for (const warm::PatchWarm& P : Plans)
        {
            if (!P.ok())
                continue;
            const succession::PatchLife* Life = nullptr;
            for (const succession::PatchLife& L : Lives)
                if (L.patch == P.patch && L.ok())
                    Life = &L;
            const lowpoly::Shape Shape = warm::art::patch(Def, *Ride, P, Life, Registry);
            if (Shape.empty())
                continue;
            auto* Mesh = NewObject<UProceduralMeshComponent>(this);
            Mesh->SetupAttachment(GetRootComponent());
            Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Mesh->bAffectDistanceFieldLighting = false;
            Mesh->RegisterComponent();
            LowPolyMesh::AddSection(*Mesh, 0, Shape, Paint);
            Meshes.Add(Mesh);
            Triangles += int32(Shape.size() / 3);
        }
    }

    Built = MoveTemp(Plans);
    BuiltRide = Ride;
    BuiltField = Field.Checksum();
    BuiltLife = Surface.LifeDigest();
    BuiltSeason = Ledger.season;
    LocalDigest = Digest;
    LocalRide = Ride->digest();
    bBuilt = true;
    if (HasAuthority())
    {
        ServerDigest = LocalDigest;
        ServerRide = LocalRide;
        ServerLife = BuiltLife;
        ForceNetUpdate();
    }
    UE_LOG(LogTemp, Display, TEXT("WarmRegions built: %s; %d forms, %d springs, %d pans, %d dunes, %d rock solids, %d triangles, season %u; ride %016llx, life %016llx, digest %016llx"),
           *Regions, Forms, Springs, Pans, Dunes, Solids.Num(), Triangles, Ledger.season, (unsigned long long)LocalRide, (unsigned long long)BuiltLife,
           (unsigned long long)LocalDigest);
}

// ---------------------------------------------------------------------------------------------

void UWarmRegionsFeature::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    Start = WarmRegionsArt::FromCommandLine(FCommandLine::Get());
    // PlanetGround first, so its source is in place for this one to wrap and its snapshot is shared.
    FString List;
    FParse::Value(FCommandLine::Get(), TEXT("PastureFeatures="), List, false);
    if (IsListed(List, TEXT("PlanetGround")))
        Collection.InitializeDependency<UPlanetGroundFeature>();
    if (UGenerationFieldFeature* Field = Collection.InitializeDependency<UGenerationFieldFeature>())
    {
        Previous = Field->GetSource();
        Field->SetSource([this](genfield::Field& Next) { return Fill(Next); });
    }
    else
        UE_LOG(LogTemp, Warning, TEXT("WarmRegions needs -PastureFeatures=GenerationField,Succession as well"));
    if (!IsListed(List, TEXT("Succession")))
        UE_LOG(LogTemp, Warning, TEXT("WarmRegions needs -PastureFeatures=Succession: it grows the warm families and biomes"));

    // Register through Succession's own API on every peer, before the first plan. Its registry is a
    // process-wide static: the first live feature keeps the stock copy, the last puts it back.
    FWarmRegionsShared& Shared = WarmRegionsShared();
    Shared.Live.RemoveAll([](const TWeakObjectPtr<UWarmRegionsFeature>& F) { return !F.IsValid(); });
    if (Shared.Live.IsEmpty())
    {
        Shared.Saved = SuccessionArt::Registry();
        warm::registerWith(SuccessionArt::Registry());
        SuccessionArt::ClaimedFamilies().clear();
        for (const warm::WarmFamily& F : warm::warmFamilies())
            SuccessionArt::ClaimedFamilies().push_back(F.family.name);
        // Each world's Succession plans its own field: use the ride built for that field.
        SuccessionArt::SettingsHook() = [](succession::Settings& Settings, const genfield::Field& Field) {
            for (const TWeakObjectPtr<UWarmRegionsFeature>& F : WarmRegionsShared().Live)
                if (F.IsValid() && WarmRegionsArt::ApplyRide(Settings, Field, F->CurrentRide()))
                    return;
        };
    }
    Shared.Live.Add(this);
    bRegistered = true;
}

void UWarmRegionsFeature::Deinitialize()
{
    if (UGenerationFieldFeature* Field = GetWorld() ? GetWorld()->GetSubsystem<UGenerationFieldFeature>() : nullptr)
        Field->SetSource(Previous);
    Previous = {};
    if (bRegistered)
    {
        FWarmRegionsShared& Shared = WarmRegionsShared();
        Shared.Live.RemoveAll([this](const TWeakObjectPtr<UWarmRegionsFeature>& F) { return !F.IsValid() || F.Get() == this; });
        if (Shared.Live.IsEmpty())
        {
            SuccessionArt::Registry() = Shared.Saved;
            SuccessionArt::ClaimedFamilies().clear();
            SuccessionArt::SettingsHook() = nullptr;
        }
        bRegistered = false;
    }
    Ride.reset();
    Wrapped.reset();
    Super::Deinitialize();
}

void UWarmRegionsFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_Client)
        return;
    World.SpawnActor<AWarmRegions>(AWarmRegions::StaticClass(), FTransform::Identity);
}

bool UWarmRegionsFeature::Fill(genfield::Field& Next)
{
    if (Previous && !Previous(Next))
        return false; // Wait for the wrapped source, such as a planet snapshot.
    const TArray<double> Layout = GenerationFieldMesh::PackLayout(Next.layout);
    const FIntPoint Patches(Next.layout.patchesX, Next.layout.patchesY);
    if (Wrapped && WrappedOn == Next.ground.get() && WrappedLayout == Layout && WrappedSeed == Next.seed && WrappedPatches == Patches)
    {
        Next.ground = Wrapped; // The same pointer, so AGenerationField::Refresh does not rebuild for nothing.
        return true;
    }
    WrappedOn = Next.ground.get();
    WrappedLayout = Layout;
    WrappedSeed = Next.seed;
    WrappedPatches = Patches;
    Wrapped.reset();
    Ride.reset();
    // The planet: PlanetGround's snapshot when it runs (its source has filled Next by now), else our
    // own, simulated once on this peer. Every peer simulates the same seed and step.
    const planet::World* World = nullptr;
    const UPlanetGroundFeature* Planet = GetWorld() ? GetWorld()->GetSubsystem<UPlanetGroundFeature>() : nullptr;
    if (Planet && Planet->IsReady())
        World = Planet->GetSnapshot().world.get();
    else
    {
        if (!Own.world)
        {
            const double Began = FPlatformTime::Seconds();
            Own = planetground::simulate(Start.Seed, 4, Start.Step);
            UE_LOG(LogTemp, Display, TEXT("WarmRegions simulated planet %u to step %d in %.0f ms, world %016llx"), Start.Seed, Start.Step,
                   1000 * (FPlatformTime::Seconds() - Began), (unsigned long long)planetground::digest(Own));
        }
        World = Own.world.get();
    }
    const warm::PlanetRide Made = warm::ridePlanet(*World, Next);
    if (!Made.ok())
    {
        Why = WarmRegionsText(Made.error);
        UE_LOG(LogTemp, Error, TEXT("WarmRegions refused: %s. The field keeps its ground."), *Why);
        return true;
    }
    Why.Reset();
    Ride = Made.ride;
    Wrapped = std::make_shared<warm::WarmGround>(Ride);
    Next.ground = Wrapped;
    FString Stations;
    for (const warm::StationInfo& S : Ride->stations())
        Stations += FString::Printf(TEXT("%s%d %s (%.0f m, %.1f C)"), Stations.IsEmpty() ? TEXT("") : TEXT(" > "), S.cell,
                                    UTF8_TO_TCHAR(warm::regionName(warm::classify(S.reading.climate))), S.reading.elevation, S.reading.temperature);
    UE_LOG(LogTemp, Display, TEXT("WarmRegions ride: %s; %d springs, %d pans, %d sinkholes, %d dunes; ride %016llx"), *Stations,
           int32(Ride->springs().size()), int32(Ride->pans().size()), int32(Ride->sinkholes().size()), int32(Ride->dunes().size()),
           (unsigned long long)Ride->digest());
    return true;
}

namespace
{
// WarmRegions.Readout: each patch's region, forms and water on this peer.
FAutoConsoleCommandWithWorldAndArgs GWarmRegionsReadout(
    TEXT("WarmRegions.Readout"), TEXT("Logs each warm patch's region, forms, sand and water."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World) {
        const AWarmRegions* Warm = AWarmRegions::Find(World);
        if (!Warm || !Warm->Ride())
            return;
        for (const warm::PatchWarm& P : Warm->Plans())
        {
            const warm::Climate C = Warm->Ride()->climate(Warm->Ride()->layout().originX + (double(P.patch.x) + 0.5) * Warm->Ride()->layout().patchSize);
            UE_LOG(LogTemp, Display, TEXT("WarmRegions %lld,%lld %s (%s): rain %.2f, warmth %.2f, sand %.2f; %d forms, %.0f%% sand, %d dunes, %d springs, %d pans%s"),
                   (long long)P.patch.x, (long long)P.patch.y, UTF8_TO_TCHAR(warm::regionName(P.region)), UTF8_TO_TCHAR(warm::regionCode(P.region)), C.rain,
                   C.warmth, C.sand, int32(P.forms.size()), 100 * P.sand, int32(P.dunes.size()), int32(P.springs.size()), int32(P.pans.size()),
                   P.panWet ? TEXT(" (wet)") : TEXT(""));
        }
    }));
} // namespace
