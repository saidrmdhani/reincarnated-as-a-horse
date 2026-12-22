#include "Features/StormScars/StormScarsActor.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/AudioComponent.h"
#include "Components/BoxComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/BridgeSpan/BridgeSpanActor.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/StreamFord/StreamFordActor.h"
#include "Features/Succession/SuccessionActor.h"
#include "Features/Weather/Soundscape.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include <algorithm>
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"

// Succession's disturbance kinds, which StormScars' vegetation values name directly.
static_assert(uint8(stormscars::Vegetation::Burn) == uint8(succession::Disturb::Burn) &&
              uint8(stormscars::Vegetation::Flood) == uint8(succession::Disturb::Flood) &&
              uint8(stormscars::Vegetation::Windthrow) == uint8(succession::Disturb::Windthrow) &&
              uint8(stormscars::Vegetation::Clear) == uint8(succession::Disturb::Clear));

StormScarsArt::FStart StormScarsArt::FromCommandLine(const TCHAR* CommandLine)
{
    FStart Out;
    Out.bSave = !FParse::Param(CommandLine, TEXT("StormScarsNoSave"));
    FParse::Value(CommandLine, TEXT("StormScarsFile="), Out.File);
    FParse::Value(CommandLine, TEXT("StormScarsHourSeconds="), Out.HourSeconds);
    FParse::Value(CommandLine, TEXT("StormScarsScenario="), Out.Scenario);
    FParse::Value(CommandLine, TEXT("StormScarsSeasonHours="), Out.SeasonHours);
    Out.bTestEvents = FParse::Param(CommandLine, TEXT("StormScarsTestEvents"));
    Out.bPlanet = FParse::Param(CommandLine, TEXT("StormScarsPlanet"));
    Out.HourSeconds = FMath::Clamp(Out.HourSeconds, 0.f, 3600.f);
    Out.SeasonHours = FMath::Clamp(Out.SeasonHours, 0, 100000);
    return Out;
}

FLinearColor StormScarsArt::TintColour(uint8 Tint)
{
    // Broad diorama colours: muddy water and pale foam, warm silt and straw, charcoal and ash, a hot
    // flame that is the strongest accent on the field, and fresh green for recovery.
    switch (Tint)
    {
    case stormscars::Water: return FLinearColor(0.10f, 0.20f, 0.24f);
    case stormscars::Foam: return FLinearColor(0.78f, 0.80f, 0.76f);
    case stormscars::Silt: return FLinearColor(0.42f, 0.33f, 0.20f);
    case stormscars::Driftwood: return FLinearColor(0.36f, 0.30f, 0.24f);
    case stormscars::CrackedMud: return FLinearColor(0.50f, 0.42f, 0.32f);
    case stormscars::Dust: return FLinearColor(0.66f, 0.56f, 0.40f);
    case stormscars::Kelp: return FLinearColor(0.17f, 0.20f, 0.10f);
    case stormscars::WetEarth: return FLinearColor(0.16f, 0.12f, 0.09f);
    case stormscars::Bolt: return FLinearColor(1.0f, 0.97f, 0.80f);
    case stormscars::Burnt: return FLinearColor(0.07f, 0.06f, 0.05f);
    case stormscars::AshGrey: return FLinearColor(0.40f, 0.39f, 0.37f);
    case stormscars::EmberGlow: return FLinearColor(1.0f, 0.36f, 0.06f);
    case stormscars::Flame: return FLinearColor(1.0f, 0.55f, 0.12f);
    case stormscars::SmokeGrey: return FLinearColor(0.22f, 0.22f, 0.23f);
    case stormscars::Spray: return FLinearColor(0.70f, 0.78f, 0.82f);
    case stormscars::Bark: return FLinearColor(0.28f, 0.18f, 0.10f);
    case stormscars::Charred: return FLinearColor(0.04f, 0.035f, 0.03f);
    case stormscars::Fresh: return FLinearColor(0.30f, 0.52f, 0.16f);
    case stormscars::Earth: return FLinearColor(0.34f, 0.24f, 0.15f);
    case stormscars::Rock: return FLinearColor(0.46f, 0.44f, 0.41f);
    case stormscars::Storm: return FLinearColor(0.30f, 0.32f, 0.35f);
    case stormscars::Straw: return FLinearColor(0.70f, 0.62f, 0.38f);
    default: return FLinearColor(0.5f, 0.5f, 0.5f);
    }
}

FName StormScarsArt::PieceName(const stormscars::Piece& Piece)
{
    // The box is part of the name: a piece whose box changes gets a new component, never a stale one.
    return FName(*FString::Printf(TEXT("StormScars_%s_%016llx_%08x"), UTF8_TO_TCHAR(stormscars::markName(Piece.mark)), static_cast<unsigned long long>(Piece.id),
                                  uint32(stormscars::boxKey(Piece.box))));
}

FTransform StormScarsArt::ToTransform(const stormscars::Box& Box)
{
    return FTransform(FRotator(Box.pitch, Box.yaw, Box.roll), FVector(Box.x, Box.y, Box.z));
}

FString StormScarsArt::Text(const std::string& S) { return FString(UTF8_TO_TCHAR(S.c_str())); }

std::vector<stormscars::Hazard> StormScarsArt::ScenarioFrom(const FString& Scenario)
{
    using stormscars::Hazard;
    if (Scenario.Equals(TEXT("All"), ESearchCase::IgnoreCase))
        return {Hazard::Fire, Hazard::Gale, Hazard::Lightning, Hazard::Flood, Hazard::Tornado, Hazard::Surge, Hazard::Landslide, Hazard::Drought};
    if (Scenario.Equals(TEXT("BridgeFlood"), ESearchCase::IgnoreCase))
        return {Hazard::Flood};
    TArray<FString> Names;
    Scenario.ParseIntoArray(Names, TEXT("+"));
    std::vector<Hazard> Out;
    for (const FString& Name : Names)
    {
        if (const std::optional<Hazard> Kind = stormscars::hazardFrom(TCHAR_TO_UTF8(*Name.TrimStartAndEnd().ToLower())))
            Out.push_back(*Kind);
        else
            UE_LOG(LogTemp, Warning, TEXT("StormScars scenario: no hazard called %s"), *Name);
    }
    return Out;
}

int32 StormScarsArt::BatchKey(stormscars::Shape Shape, uint8 Tint) { return int32(Shape) * 64 + Tint; }

StormScarsArt::FBatches StormScarsArt::ToBatches(const std::vector<stormscars::Piece>& Pieces)
{
    FBatches Out;
    for (const stormscars::Piece& P : Pieces)
    {
        FTransform T = ToTransform(P.box);
        T.SetScale3D(FVector(P.box.hx, P.box.hy, P.box.hz) / 50.0); // The engine shapes are 100 cm and centred.
        FBatchList& List = Out.FindOrAdd(BatchKey(P.shape, P.tint));
        List.Transforms.Add(T);
        List.Hash = genfield::mix(List.Hash ^ stormscars::boxKey(P.box));
    }
    return Out;
}

TArray<int32> StormScarsArt::FBatchMemo::Changed(const FBatches& Next)
{
    TArray<int32> Out;
    for (const TPair<int32, FBatchList>& Entry : Next)
    {
        const uint64* Was = Shown.Find(Entry.Key);
        if (!Was || *Was != Entry.Value.Hash)
        {
            Out.Add(Entry.Key);
            Shown.Add(Entry.Key, Entry.Value.Hash);
        }
    }
    for (auto It = Shown.CreateIterator(); It; ++It)
        if (!Next.Contains(It.Key()))
        {
            Out.Add(It.Key()); // Now empty: cleared once, then forgotten.
            It.RemoveCurrent();
        }
    return Out;
}

FStormScarsEventRep StormScarsArt::ToRep(const stormscars::Event& E)
{
    FStormScarsEventRep R;
    R.Seq = E.seq, R.Hour = E.hour, R.Kind = uint8(E.kind), R.Variant = uint8(E.variant), R.Origin = uint8(E.origin);
    R.X = E.x, R.Y = E.y, R.Radius = E.radius, R.Heading = E.heading, R.Intensity = E.intensity;
    R.PlanetStep = E.planetStep, R.PlanetCell = E.planetCell, R.BridgeSeq = E.bridgeSeq, R.bVegetation = E.vegetation;
    return R;
}

stormscars::Event StormScarsArt::FromRep(const FStormScarsEventRep& R)
{
    stormscars::Event E;
    E.seq = R.Seq, E.hour = R.Hour, E.kind = stormscars::Hazard(R.Kind), E.variant = stormscars::Variant(R.Variant), E.origin = stormscars::Origin(R.Origin);
    E.x = R.X, E.y = R.Y, E.radius = R.Radius, E.heading = R.Heading, E.intensity = R.Intensity;
    E.planetStep = R.PlanetStep, E.planetCell = R.PlanetCell, E.bridgeSeq = R.BridgeSeq, E.vegetation = R.bVegetation;
    return E;
}

namespace
{
const TCHAR* StormScarsShapeMesh(stormscars::Shape Shape)
{
    switch (Shape)
    {
    case stormscars::Shape::Cylinder: return TEXT("/Engine/BasicShapes/Cylinder.Cylinder");
    case stormscars::Shape::Cone: return TEXT("/Engine/BasicShapes/Cone.Cone");
    case stormscars::Shape::Sphere: return TEXT("/Engine/BasicShapes/Sphere.Sphere");
    default: return TEXT("/Engine/BasicShapes/Cube.Cube");
    }
}

USoundscape* StormScarsSoundscape(const UWorld* World)
{
    AWorldSettings* Settings = World ? World->GetWorldSettings() : nullptr;
    return Settings ? Settings->FindComponentByClass<USoundscape>() : nullptr;
}
} // namespace

// ---------------------------------------------------------------------------------------------

AStormScars::AStormScars()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
    USceneComponent* Origin = CreateDefaultSubobject<USceneComponent>(TEXT("Origin"));
    Origin->SetMobility(EComponentMobility::Static); // So the static collision boxes can attach to it.
    SetRootComponent(Origin);
}

void AStormScars::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AStormScars, Hour);
    DOREPLIFETIME(AStormScars, HourStart);
    DOREPLIFETIME(AStormScars, HourSeconds);
    DOREPLIFETIME(AStormScars, Events);
    DOREPLIFETIME(AStormScars, ServerLedgerDigest);
    DOREPLIFETIME(AStormScars, ServerScarDigest);
    DOREPLIFETIME(AStormScars, ServerScarKey);
}

AStormScars* AStormScars::Find(const UWorld* World)
{
    if (!World)
        return nullptr;
    TActorIterator<AStormScars> It(const_cast<UWorld*>(World));
    return It ? *It : nullptr;
}

void AStormScars::Configure(const StormScarsArt::FStart& InStart)
{
    Start = InStart;
    HourSeconds = Start.HourSeconds;
}

double AStormScars::HourNow() const
{
    if (HourSeconds <= 0)
        return Hour;
    const AGameStateBase* State = GetWorld()->GetGameState();
    const double Now = State ? State->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds();
    return Hour + FMath::Clamp((Now - HourStart) / HourSeconds, 0.0, 0.999);
}

stormscars::Travel AStormScars::TravelNow() const
{
    return Terrain ? stormscars::travel(*Terrain, Ledger, Ledger.hour, Placed) : stormscars::Travel{};
}

int32 AStormScars::CountSolids(stormscars::Mark Mark) const
{
    const FString Prefix = FString::Printf(TEXT("StormScars_%s_"), UTF8_TO_TCHAR(stormscars::markName(Mark)));
    int32 N = 0;
    for (const TPair<FName, TObjectPtr<UBoxComponent>>& Entry : Solids)
        N += Entry.Value && Entry.Key.ToString().StartsWith(Prefix);
    return N;
}

bool AStormScars::MatchesAuthority() const
{
    return IsReady() && ServerLedgerDigest != 0 && Ledger.digest() == ServerLedgerDigest && PlacedKey == ScarKey() && ServerScarKey == PlacedKey &&
           PlacedDigest == ServerScarDigest;
}

uint64 AStormScars::BridgeKey() const
{
    if (!Terrain || !Terrain->bridge.present)
        return 0;
    const stormscars::BridgeView& B = Terrain->bridge;
    return genfield::mix(B.debrisSeq ^ (uint64(B.generation) << 40) ^ (uint64(B.standing) << 63));
}

void AStormScars::BuildTerrain(const AGenerationField& Field)
{
    FieldCopy = Field.Definition();
    FieldChecksum = Field.Checksum();
    // The stream, when StreamFord has carved one into the field (Tick waits for it to be ready).
    const UStreamFordFeature* Ford = GetWorld()->GetSubsystem<UStreamFordFeature>();
    const stream::Ground* Stream = Ford && Ford->IsReady() ? Ford->GetStream() : nullptr;
    Terrain = stormscars::terrainFor(FieldCopy, Stream);
    UE_LOG(LogTemp, Display, TEXT("StormScars terrain: %d x %d patches%s"), FieldCopy.layout.patchesX, FieldCopy.layout.patchesY,
           Stream ? TEXT(", with the stream, its ford and raised route") : TEXT(", no stream"));
}

void AStormScars::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    AGenerationField* Field = AGenerationField::Find(GetWorld());
    if (!Field || !Field->IsBuilt())
        return;
    // StreamFord carves the field again once its stream is ready: wait for that carving.
    if (GetWorld()->GetSubsystem<UStreamFordFeature>() && !GetWorld()->GetSubsystem<UStreamFordFeature>()->IsReady())
        return;
    if (!Terrain || Field->Checksum() != FieldChecksum)
        BuildTerrain(*Field);
    // With BridgeSpan on, wait for its site (and so the keep-clear rectangle) before any scar exists,
    // so no physical scar is ever placed on the crossing first. Give up after 30 s if it never comes.
    const ABridgeSpanActor* SpanActor = ABridgeSpanActor::Find(GetWorld());
    if (GetWorld()->GetSubsystem<UBridgeSpanFeature>() && !(SpanActor && SpanActor->GetSite()) && (BridgeWait += DeltaSeconds) < 30)
        return;
    // BridgeSpan's current state, read through its public interface on every peer.
    if (const ABridgeSpanActor* Bridge = SpanActor; Bridge && Bridge->GetSite())
    {
        const bridgespan::Site& S = *Bridge->GetSite();
        const auto F = bridgespan::detail::frame(S);
        const bridgespan::State St = Bridge->GetState();
        stormscars::BridgeView& B = Terrain->bridge;
        B.present = true, B.cx = F.cx, B.cy = F.cy, B.ax = F.ax, B.ay = F.ay;
        B.halfSpan = bridgespan::detail::cm(S.halfSpan), B.halfWidth = bridgespan::detail::cm(S.halfWidth), B.deckTop = bridgespan::detail::cm(S.deckTop);
        B.standing = St.standing(), B.debrisSeq = St.debrisSeq, B.generation = St.generation;
        Terrain->keep = {stormscars::keepFor(B, bridgespan::detail::cm(S.runA), bridgespan::detail::cm(S.runB), Bridge->GetDesign().approach)};
    }

    if (HasAuthority())
    {
        if (!bLoaded)
        {
            LoadOrStart();
            // The loaded history is the past; everything the server stages from here, in this very
            // tick too, arrives live on a listen server's host.
            Join();
            Publish();
        }
        bHaveLedger = true;
        // Scenario hazards, one per hour from the start.
        if (!ScenarioQueue.empty() && (Ledger.events.empty() || Ledger.hour > Ledger.events.back().hour))
        {
            const stormscars::Hazard Kind = ScenarioQueue.front();
            ScenarioQueue.erase(ScenarioQueue.begin());
            Propose(stormscars::site(*Terrain, Kind, 1, Ledger.seed, Ledger.events.size() + 1, stormscars::Variant::Plain, stormscars::Origin::Scenario));
        }
        if (HourSeconds > 0 && (Clock += DeltaSeconds) >= HourSeconds)
        {
            Clock -= HourSeconds;
            AdvanceHours(1);
        }
        StagePlanet();
        ApplyPeaks();
    }
    else if (!ReadReplicated())
        return;

    if (!bJoined)
        Join();
    PlayOneShots();
    if (PlacedKey != ScarKey())
        Place();
    PlaceEffects(DeltaSeconds);
    OffsetWater(DeltaSeconds);
}

void AStormScars::EndPlay(const EEndPlayReason::Type Reason)
{
    // Hand StreamFord's water back at its own level.
    if (WaterOffset != 0)
        for (TActorIterator<AStreamWater> It(GetWorld()); It; ++It)
            It->SetActorLocation(FVector::ZeroVector);
    Super::EndPlay(Reason);
}

// ---------------------------------------------------------------------------------------------
// Server

void AStormScars::LoadOrStart()
{
    bLoaded = true;
    Ledger = stormscars::Ledger{};
    Ledger.seed = FieldCopy.seed;
    const FString Path = Start.bSave ? (!Start.File.IsEmpty() ? Start.File : FPaths::ProjectSavedDir() / FString::Printf(TEXT("StormScars-%llu-%dx%d.txt"), (unsigned long long)FieldCopy.seed,
                                                                                                                     int32(FieldCopy.layout.patchesX), int32(FieldCopy.layout.patchesY)))
                                     : FString();
    Start.File = Path;
    FString Text;
    if (!Path.IsEmpty() && FFileHelper::LoadFileToString(Text, *Path))
    {
        std::string Why;
        std::optional<stormscars::Ledger> Loaded = stormscars::load(TCHAR_TO_UTF8(*Text), FieldCopy.seed, &Why);
        if (Loaded && !std::all_of(Loaded->events.begin(), Loaded->events.end(), [&](const stormscars::Event& E) { return stormscars::insideField(E, FieldCopy.layout); }))
            Loaded.reset(), Why = "a hazard lies off this field: the file was made for another layout";
        if (Loaded)
        {
            Ledger = std::move(*Loaded);
            UE_LOG(LogTemp, Display, TEXT("StormScars loaded %d hazards at hour %u from %s"), int32(Ledger.events.size()), Ledger.hour, *Path);
        }
        else
        {
            // Refused whole: keep it for inspection, start with no history.
            const FString Backup = Path + TEXT(".refused");
            if (!IFileManager::Get().FileExists(*Backup) && IFileManager::Get().Move(*Backup, *Path, false))
            {
                UE_LOG(LogTemp, Warning, TEXT("StormScars file %s refused (%s); moved to .refused, starting with no history"), *Path, *StormScarsArt::Text(Why));
            }
            else
            {
                Start.bSave = false;
                UE_LOG(LogTemp, Warning, TEXT("StormScars file %s refused (%s); could not archive it, saving disabled"), *Path, *StormScarsArt::Text(Why));
            }
        }
    }
    else if (!Path.IsEmpty() && IFileManager::Get().FileExists(*Path))
    {
        // Publish runs immediately after loading. Never replace an unreadable history with an empty one.
        Start.bSave = false;
        UE_LOG(LogTemp, Warning, TEXT("StormScars could not read %s; saving disabled"), *Path);
    }
    LastSeasonHour = Ledger.hour;
    // A restart with the same scenario stages only what the saved history does not already hold.
    const std::vector<stormscars::Hazard> Wanted = StormScarsArt::ScenarioFrom(Start.Scenario);
    ScenarioQueue = stormscars::scenarioLeft(Ledger, Wanted);
    if (!Wanted.empty())
        UE_LOG(LogTemp, Display, TEXT("StormScars scenario %s: %d of %d hazards to stage"), *Start.Scenario, int32(ScenarioQueue.size()), int32(Wanted.size()));
    if (Start.bPlanet)
    {
        // The planet runs on a background task to its start step; hazards then follow the hours.
        int32 Seed = 73, Depth = 4, Step = 240;
        FParse::Value(FCommandLine::Get(), TEXT("PlanetSeed="), Seed);
        FParse::Value(FCommandLine::Get(), TEXT("PlanetDepth="), Depth);
        FParse::Value(FCommandLine::Get(), TEXT("PlanetStep="), Step);
        FString AnchorText;
        FParse::Value(FCommandLine::Get(), TEXT("PlanetAnchor="), AnchorText, false);
        PlanetTask = UE::Tasks::Launch(
            UE_SOURCE_LOCATION,
            [Seed, Depth, Step, AnchorText] {
                const planetground::Snapshot Snap = planetground::simulate(uint32(Seed), FMath::Clamp(Depth, 1, 5), FMath::Max(Step, 1));
                planetground::Anchor A = planetground::temperate(Snap);
                TArray<FString> Parts;
                if (AnchorText.ParseIntoArray(Parts, TEXT(",")) == 3)
                    A = {FCString::Atoi(*Parts[0]), FCString::Atod(*Parts[1]), FCString::Atod(*Parts[2])};
                FPlanet P;
                P.World = std::make_shared<planet::World>(*Snap.world);
                P.Cell = Snap.world->grid.nearest(planet::cube(A.face, A.u, A.v));
                P.StartStep = Snap.step;
                return P;
            },
            UE::Tasks::ETaskPriority::BackgroundNormal);
    }
}

void AStormScars::Publish()
{
    Hour = int32(Ledger.hour);
    HourStart = GetWorld()->GetTimeSeconds() - Clock;
    Events.Reset();
    for (const stormscars::Event& E : Ledger.events)
        Events.Add(StormScarsArt::ToRep(E));
    ServerLedgerDigest = Ledger.digest();
    ForceNetUpdate();
    Save();
}

void AStormScars::Save() const
{
    if (!Start.bSave || Start.File.IsEmpty() || !bLoaded)
        return;
    // Written whole to a temporary file, then moved over the old one.
    const FString Temp = Start.File + TEXT(".tmp");
    const bool bWrote = FFileHelper::SaveStringToFile(StormScarsArt::Text(stormscars::save(Ledger)), *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) &&
                        IFileManager::Get().Move(*Start.File, *Temp, true, true);
    UE_LOG(LogTemp, Display, TEXT("StormScars %s %d hazards at hour %u to %s"), bWrote ? TEXT("saved") : TEXT("could not save"), int32(Ledger.events.size()),
           Ledger.hour, *Start.File);
}

stormscars::Verdict AStormScars::Propose(stormscars::Event E)
{
    if (!HasAuthority() || !Terrain || !bLoaded)
        return stormscars::Verdict::Malformed;
    if (E.radius == 0)
        E = stormscars::site(*Terrain, E.kind, E.power(), Ledger.seed, Ledger.events.size() + 1, E.variant, E.origin);
    const stormscars::Verdict V = Ledger.propose(E, FieldCopy.layout);
    UE_LOG(LogTemp, Display, TEXT("StormScars %s %s (%s) at (%.0f, %.0f) radius %.0f: %s, hour %u, %d hazards"), UTF8_TO_TCHAR(stormscars::originName(E.origin)),
           UTF8_TO_TCHAR(stormscars::hazardName(E.kind)), UTF8_TO_TCHAR(stormscars::variantName(E.variant)), E.cx(), E.cy(), E.r(),
           UTF8_TO_TCHAR(stormscars::verdictName(V)), Ledger.hour, int32(Ledger.events.size()));
    if (V == stormscars::Verdict::Accepted)
        Publish();
    return V;
}

void AStormScars::AdvanceHours(uint32 Hours)
{
    if (!HasAuthority() || !bLoaded)
        return;
    if (const std::string Error = Ledger.advance(Hours); !Error.empty())
    {
        UE_LOG(LogTemp, Warning, TEXT("StormScars: %s"), *StormScarsArt::Text(Error));
        return;
    }
    // The living surface's seasons, when linked: one per SeasonHours of hazard time.
    if (Start.SeasonHours > 0)
        if (ASuccession* Surface = ASuccession::Find(GetWorld()))
        {
            const uint32 Seasons = (Ledger.hour - LastSeasonHour) / uint32(Start.SeasonHours);
            if (Seasons > 0)
            {
                Surface->AdvanceSeasons(Seasons);
                LastSeasonHour += Seasons * uint32(Start.SeasonHours);
            }
        }
    Publish();
}

void AStormScars::ApplyPeaks()
{
    // Each hazard's lasting effects on other slices, decided once, at its peak, and recorded, so a
    // reload, a rebuild or a late joiner never applies them again.
    ABridgeSpanActor* Bridge = ABridgeSpanActor::Find(GetWorld());
    ASuccession* Surface = ASuccession::Find(GetWorld());
    bool bChanged = false;
    for (stormscars::Event& E : Ledger.events)
    {
        if (E.bridgeSeq != 0 && E.vegetation)
            continue;
        if (Ledger.hour < E.hour + uint32(FMath::CeilToInt(stormscars::timing(E.kind).rise)))
            continue;
        if (E.bridgeSeq == 0)
        {
            if (!Bridge)
                E.bridgeSeq = stormscars::kBridgeUntouched, bChanged = true;
            else if (Bridge->IsPlaced())
            {
                E.bridgeSeq = stormscars::kBridgeUntouched;
                if (const std::optional<bool> AsFlood = stormscars::takesBridge(*Terrain, E))
                {
                    const bridgespan::Verdict V = Bridge->RequestDamage(*AsFlood ? bridgespan::Cause::Flood : bridgespan::Cause::Storm, 0);
                    if (V == bridgespan::Verdict::Accepted)
                        E.bridgeSeq = uint32(Bridge->GetState().lastSeq);
                    UE_LOG(LogTemp, Display, TEXT("StormScars %s %u reaches the bridge: %s"), UTF8_TO_TCHAR(stormscars::hazardName(E.kind)), E.seq,
                           UTF8_TO_TCHAR(bridgespan::verdictName(V)));
                }
                bChanged = true;
            }
        }
        if (!E.vegetation)
        {
            if (!Surface)
                E.vegetation = true, bChanged = true;
            else if (Surface->IsBuilt())
            {
                for (const stormscars::Vegetation& V : stormscars::vegetation(E))
                {
                    succession::Disturbance D;
                    D.kind = succession::Disturb(uint8(V.kind)), D.x = V.x, D.y = V.y, D.radius = V.radius, D.intensity = V.intensity, D.heading = V.heading;
                    FString Why;
                    if (!Surface->Disturb(D, Why))
                        UE_LOG(LogTemp, Warning, TEXT("StormScars: the living surface refused a disturbance: %s"), *Why);
                }
                E.vegetation = true, bChanged = true;
                UE_LOG(LogTemp, Display, TEXT("StormScars %s %u reaches the living surface"), UTF8_TO_TCHAR(stormscars::hazardName(E.kind)), E.seq);
            }
        }
    }
    if (bChanged)
        Publish();
}

void AStormScars::StagePlanet()
{
    if (PlanetTask && PlanetTask->IsCompleted())
    {
        Planet = PlanetTask->GetResult();
        PlanetTask.Reset();
        UE_LOG(LogTemp, Display, TEXT("StormScars planet: watching cell %d from step %d"), Planet->Cell, Planet->StartStep);
    }
    if (!Planet)
        return;
    // One planet step is six hours. Catch up at most a day of steps per tick.
    const int32 Target = Planet->StartStep + int32(Ledger.hour / 6);
    const int32 Until = FMath::Min(Target, Planet->World->step + 4);
    if (Planet->World->step >= Until)
        return;
    for (const stormscars::Report& R : stormscars::scanPlanet(*Planet->World, Planet->Cell, Until))
    {
        // After a restart the simulation is replayed from its start: a report already in the
        // ledger happened before, and its peak was applied then.
        const stormscars::Event E = stormscars::localize(R, *Terrain, Ledger.seed);
        if (!stormscars::recorded(Ledger, E))
            Propose(E);
    }
}

// ---------------------------------------------------------------------------------------------
// Every peer

void AStormScars::Join()
{
    // Everything already in the ledger when this peer first holds it happened before it joined.
    bJoined = true;
    JoinSeq = SeenSeq = Ledger.events.empty() ? 0 : Ledger.events.back().seq;
    UE_LOG(LogTemp, Display, TEXT("StormScars joined at hour %u with %d hazards in the ledger"), Ledger.hour, int32(Ledger.events.size()));
}

bool AStormScars::ReadReplicated()
{
    if (ServerLedgerDigest == 0)
        return false;
    stormscars::Ledger L;
    L.seed = FieldCopy.seed;
    L.hour = uint32(FMath::Max(Hour, 0));
    for (const FStormScarsEventRep& R : Events)
        L.events.push_back(StormScarsArt::FromRep(R));
    if (L.digest() != ServerLedgerDigest || !L.validate().empty())
        return false; // Part of an update has arrived; wait for the rest.
    if (L.digest() != Ledger.digest())
        Ledger = std::move(L);
    bHaveLedger = true;
    return true;
}

void AStormScars::PlayOneShots()
{
    // Hazards that arrive while this peer watches: the lightning fork and a fracture's crack. Never
    // for anything that was already in the ledger when this peer joined.
    for (const stormscars::Event& E : Ledger.events)
    {
        if (E.seq <= SeenSeq)
            continue;
        SeenSeq = E.seq;
        const bool bStrike = E.kind == stormscars::Hazard::Lightning;
        const bool bCrack = E.kind == stormscars::Hazard::Landslide;
        if (!bStrike && !bCrack)
            continue;
        ++OneShotCount;
        UE_LOG(LogTemp, Display, TEXT("StormScars one-shot for %s %u on this peer"), UTF8_TO_TCHAR(stormscars::hazardName(E.kind)), E.seq);
        if (GetNetMode() == NM_DedicatedServer || !FApp::CanEverRender())
            continue;
        if (bStrike)
            Flashes.Add({E.seq, 0.5f});
        if (USoundscape* Scape = StormScarsSoundscape(GetWorld()); Scape && Scape->Thunder)
        {
            const FVector At(E.cx(), E.cy(), Terrain->ground(E.cx(), E.cy()) + 200);
            UGameplayStatics::PlaySoundAtLocation(GetWorld(), Scape->Thunder, At, bStrike ? 1.f : 0.8f, bStrike ? 1.1f : 1.7f);
        }
    }
}

UInstancedStaticMeshComponent* AStormScars::Batch(TMap<int32, TObjectPtr<UInstancedStaticMeshComponent>>& Set, const TCHAR* Prefix, stormscars::Shape Shape,
                                                  uint8 Tint)
{
    const int32 Key = StormScarsArt::BatchKey(Shape, Tint);
    if (TObjectPtr<UInstancedStaticMeshComponent>* Found = Set.Find(Key))
        return *Found;
    auto* B = NewObject<UInstancedStaticMeshComponent>(this, FName(*FString::Printf(TEXT("%s_%d"), Prefix, Key)));
    B->SetupAttachment(GetRootComponent());
    B->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, StormScarsShapeMesh(Shape)));
    B->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    B->SetCanEverAffectNavigation(false);
    B->SetCastShadow(Shape != stormscars::Shape::Cube || Tint == stormscars::Bark || Tint == stormscars::Driftwood || Tint == stormscars::Rock);
    if (UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"), nullptr,
                                                                  LOAD_NoWarn | LOAD_Quiet))
    {
        UMaterialInstanceDynamic* Paint = UMaterialInstanceDynamic::Create(Base, this);
        Paint->SetVectorParameterValue(TEXT("Color"), StormScarsArt::TintColour(Tint));
        B->SetMaterial(0, Paint);
    }
    B->RegisterComponent();
    Set.Add(Key, B);
    return B;
}

void AStormScars::Place()
{
    // Runs only when something scars() reads has changed (ScarKey), not every hour.
    const double Begin = FPlatformTime::Seconds();
    ++RebuildCount;
    std::vector<stormscars::Piece> Next = stormscars::scars(*Terrain, Ledger, Ledger.hour);
    const uint64 NextDigest = stormscars::digest(Next);
    PlacedKey = ScarKey();
    if (HasAuthority())
    {
        ServerScarDigest = NextDigest;
        ServerScarKey = PlacedKey;
    }
    if (bPlaced && NextDigest == PlacedDigest)
        return; // The same pieces: no collider or instance to touch.
    bPlaced = true;
    ++RedrawCount;
    Placed = std::move(Next);
    PlacedDigest = NextDigest;
    // Collision: one Static, net-addressable box per physical piece, named from its id. Ids carry
    // the event, so a scar that heals or a bridge that changes leaves no stale collider.
    TSet<FName> Wanted;
    for (const stormscars::Piece& P : Placed)
    {
        if (!P.physical)
            continue;
        const FName Name = StormScarsArt::PieceName(P);
        Wanted.Add(Name);
        if (Solids.Contains(Name))
            continue;
        UBoxComponent* Box = NewObject<UBoxComponent>(this, Name);
        Box->SetNetAddressable();
        Box->SetMobility(EComponentMobility::Static);
        Box->SetupAttachment(GetRootComponent());
        Box->SetRelativeTransform(StormScarsArt::ToTransform(P.box));
        Box->SetBoxExtent(FVector(P.box.hx, P.box.hy, P.box.hz), false);
        Box->SetCollisionProfileName(TEXT("BlockAll"));
        Box->SetGenerateOverlapEvents(false);
        Box->SetCanEverAffectNavigation(false);
        Box->SetHiddenInGame(true);
        Box->RegisterComponent();
        Solids.Add(Name, Box);
    }
    for (auto It = Solids.CreateIterator(); It; ++It)
        if (!Wanted.Contains(It.Key()))
        {
            if (It.Value())
                It.Value()->DestroyComponent();
            It.RemoveCurrent();
        }
    // The look: only the batches whose pieces changed. Not on a dedicated server.
    if (GetNetMode() != NM_DedicatedServer)
        Show(ScarBatches, ScarMemo, TEXT("StormScarsLook"), Placed);
    const stormscars::Travel T = TravelNow();
    UE_LOG(LogTemp, Display, TEXT("StormScars placed on %s: hour %u, %d hazards, %d pieces, %d solids, digest %016llx (%.1f ms). Travel: %s"),
           HasAuthority() ? TEXT("server") : TEXT("client"), Ledger.hour, int32(Ledger.events.size()), int32(Placed.size()), Solids.Num(),
           (unsigned long long)PlacedDigest, (FPlatformTime::Seconds() - Begin) * 1000, *StormScarsArt::Text(T.summary()));
}

void AStormScars::PlaceEffects(float DeltaSeconds)
{
    if (GetNetMode() == NM_DedicatedServer || !FApp::CanEverRender())
        return;
    AnimSeconds += DeltaSeconds;
    for (FFlash& F : Flashes)
        F.Left -= DeltaSeconds;
    Flashes.RemoveAll([](const FFlash& F) { return F.Left <= 0; });
    if ((EffectClock += DeltaSeconds) < 0.1f)
        return;
    EffectClock = 0;
    std::vector<stormscars::Piece> Live = stormscars::effects(*Terrain, Ledger, HourNow(), AnimSeconds);
    for (const FFlash& F : Flashes)
        for (const stormscars::Event& E : Ledger.events)
            if (E.seq == F.Seq)
                for (const stormscars::Piece& P : stormscars::strikeFork(*Terrain, E))
                    Live.push_back(P);
    // Nothing live now and nothing last time: no batch is touched.
    Show(EffectBatches, EffectMemo, TEXT("StormScarsLive"), Live);
}

void AStormScars::Show(TMap<int32, TObjectPtr<UInstancedStaticMeshComponent>>& Set, StormScarsArt::FBatchMemo& Memo, const TCHAR* Prefix,
                       const std::vector<stormscars::Piece>& Pieces)
{
    const StormScarsArt::FBatches Next = StormScarsArt::ToBatches(Pieces);
    for (const int32 Key : Memo.Changed(Next))
    {
        UInstancedStaticMeshComponent* B = Batch(Set, Prefix, stormscars::Shape(Key / 64), uint8(Key % 64));
        B->ClearInstances();
        if (const StormScarsArt::FBatchList* List = Next.Find(Key))
            B->AddInstances(List->Transforms, false, false);
    }
}

void AStormScars::OffsetWater(float DeltaSeconds)
{
    // A flood raises the stream's own water and a drought lowers it, so the bed shows through where
    // the ground stands above the lowered level. The water is client-local; only its height moves.
    if (GetNetMode() == NM_DedicatedServer || !Terrain || !Terrain->stream)
        return;
    const float Want = float(stormscars::streamOffset(Ledger, HourNow()));
    if (FMath::IsNearlyEqual(Want, WaterOffset, 0.05f))
        return;
    WaterOffset = FMath::FInterpTo(WaterOffset, Want, DeltaSeconds, 2.f);
    for (TActorIterator<AStreamWater> It(GetWorld()); It; ++It)
        It->SetActorLocation(FVector(0, 0, WaterOffset));
}

// ---------------------------------------------------------------------------------------------

UStormScarsRider::UStormScarsRider()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickInterval = 0.1f;
}

void UStormScarsRider::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    const AStormScars* Scars = AStormScars::Find(GetWorld());
    if (!Horse || !Horse->IsLocallyControlled() || !Scars || !Scars->IsReady())
        return;
    if ((CueClock += DeltaTime) >= 0.5f)
    {
        CueClock = 0;
        const FVector At = Horse->GetActorLocation();
        // Directions are told from where the rider looks: the camera, or the horse without one.
        double Facing = Horse->GetActorRotation().Yaw;
        if (const auto* PC = Cast<APlayerController>(Horse->GetController()); PC && PC->PlayerCameraManager)
            Facing = PC->PlayerCameraManager->GetCameraRotation().Yaw;
        Cues = stormscars::cues(*Scars->GetTerrain(), Scars->CurrentLedger(), Scars->HourNow(), At.X, At.Y, Facing, Scars->Scars());
        // The same cue on screen: what, which way, and where safe ground is.
        if (GEngine)
            for (int32 I = 0; I < FMath::Min<int32>(2, int32(Cues.size())); ++I)
                GEngine->AddOnScreenDebugMessage(int32(genfield::mix(stormscars::kLayer + I) & 0x7fffffff), 0.6f, FColor(255, 150, 90),
                                                 StormScarsArt::Text(Cues[size_t(I)].text));
    }
    if (GetNetMode() == NM_DedicatedServer || !FApp::CanEverRender())
        return;
    TSet<uint32> Heard;
    for (const stormscars::Cue& Cue : Cues)
    {
        Heard.Add(Cue.event);
        Sound(Cue, DeltaTime);
    }
    for (auto It = Voices.CreateIterator(); It; ++It)
        if (!Heard.Contains(It.Key()))
        {
            // Fades to the ambient beds Weather already plays once the hazard has passed.
            if (UAudioComponent* Bed = It.Value().Bed.Get())
                Bed->FadeOut(2.f, 0.f);
            It.RemoveCurrent();
        }
}

void UStormScarsRider::Sound(const stormscars::Cue& Cue, float DeltaTime)
{
    USoundscape* Scape = StormScarsSoundscape(GetWorld());
    if (!Scape)
        return;
    if (!Far)
    {
        Far = NewObject<USoundAttenuation>(this);
        Far->Attenuation.bAttenuate = Far->Attenuation.bSpatialize = true;
        Far->Attenuation.AttenuationShape = EAttenuationShape::Sphere;
        Far->Attenuation.AttenuationShapeExtents = FVector(300);
        Far->Attenuation.FalloffDistance = 5500;
    }
    FVoice& Voice = Voices.FindOrAdd(Cue.event);
    const FVector Source(Cue.x, Cue.y, Cue.z);
    const float Volume = FMath::Clamp(float(0.25 + 0.75 * Cue.loudness), 0.f, 1.f);
    // Beds that loop where the danger is: rushing water, roaring wind, crackling fire.
    USoundBase* Loop = nullptr;
    float Pitch = 1;
    switch (Cue.sound)
    {
    case stormscars::Sound::RushingWater: Loop = Scape->Creek, Pitch = 0.75f; break;
    case stormscars::Sound::Roar: Loop = Scape->Wind, Pitch = 0.7f; break;
    case stormscars::Sound::Crackle: Loop = Scape->Rain, Pitch = 1.9f; break;
    default: break;
    }
    if (Loop)
    {
        UAudioComponent* Bed = Voice.Bed.Get();
        if (!Bed)
        {
            Bed = UGameplayStatics::SpawnSoundAtLocation(GetWorld(), Loop, Source, FRotator::ZeroRotator, Volume, Pitch, 0, Far, nullptr, true);
            Voice.Bed = Bed;
        }
        if (Bed)
        {
            Bed->SetWorldLocation(Source);
            Bed->SetVolumeMultiplier(Volume);
        }
        return;
    }
    // Repeated one-shots: rocks rolling (stone hoofbeats, low), a rumble or distant thunder.
    if ((Voice.Next -= DeltaTime) > 0)
        return;
    if (Cue.sound == stormscars::Sound::RollingRocks && Scape->Hooves.Num() >= 18)
    {
        USoundBase* Rock = Scape->Hooves[int32(Weather::ESurface::Stone) * 3 + Random.RandRange(0, 2)];
        if (Rock)
            UGameplayStatics::PlaySoundAtLocation(GetWorld(), Rock, Source, Volume, Random.FRandRange(0.45f, 0.6f), 0, Far);
        Voice.Next = Random.FRandRange(0.15f, 0.4f);
    }
    else if (Scape->Thunder)
    {
        const bool bRumble = Cue.sound == stormscars::Sound::Rumble;
        UGameplayStatics::PlaySoundAtLocation(GetWorld(), Scape->Thunder, Source, Volume, bRumble ? 0.35f : 0.9f, 0, Far);
        Voice.Next = Random.FRandRange(3.f, 6.f);
    }
}

void UStormScarsRider::EndPlay(const EEndPlayReason::Type Reason)
{
    for (TPair<uint32, FVoice>& V : Voices)
        if (UAudioComponent* Bed = V.Value.Bed.Get())
            Bed->Stop();
    Voices.Reset();
    Super::EndPlay(Reason);
}

void UStormScarsRider::ServerTestEvent_Implementation(uint8 Kind, uint8 Variant, float Intensity, FVector2D At, float Radius, float Heading)
{
    AStormScars* Scars = AStormScars::Find(GetWorld());
    if (!Scars || !Scars->AllowsTestEvents())
    {
        // Riders never make hazards in play: only the planet, a scenario or a test server does.
        UE_LOG(LogTemp, Warning, TEXT("StormScars: a rider's hazard was refused; the server needs -StormScarsTestEvents"));
        ClientAnswer(uint8(stormscars::Verdict::Malformed), TEXT("hazards come from the world, not from riders"));
        return;
    }
    if (Kind >= uint8(stormscars::Hazard::Count) || Variant >= uint8(stormscars::Variant::Count) || !FMath::IsFinite(Intensity) || At.ContainsNaN() ||
        !FMath::IsFinite(Radius) || !FMath::IsFinite(Heading))
    {
        ClientAnswer(uint8(stormscars::Verdict::Malformed), TEXT("malformed"));
        return;
    }
    stormscars::Event E = stormscars::makeEvent(stormscars::Hazard(Kind), At.X, At.Y, FMath::Max(Radius, 0.f), Heading, FMath::Clamp(Intensity, 0.f, 1.f),
                                                stormscars::Variant(Variant), stormscars::Origin::Test);
    const stormscars::Verdict V = Scars->Propose(E);
    ClientAnswer(uint8(V), StormScarsArt::Text(stormscars::verdictName(V)));
}

void UStormScarsRider::ServerTestAdvance_Implementation(int32 Hours)
{
    AStormScars* Scars = AStormScars::Find(GetWorld());
    if (!Scars || !Scars->AllowsTestEvents() || Hours < 1 || Hours > 2000)
    {
        ClientAnswer(uint8(stormscars::Verdict::Malformed), TEXT("the hazard clock is the server's"));
        return;
    }
    Scars->AdvanceHours(uint32(Hours));
    ClientAnswer(uint8(stormscars::Verdict::Accepted), FString::Printf(TEXT("hour %d"), int32(Scars->CurrentLedger().hour)));
}

void UStormScarsRider::ClientAnswer_Implementation(uint8 Verdict, const FString& Why)
{
    Answers.Add(Verdict);
    UE_LOG(LogTemp, Display, TEXT("StormScars answer: %s"), *Why);
}

// ---------------------------------------------------------------------------------------------

void UStormScarsFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_Client)
        return;
    FActorSpawnParameters Params;
    Params.bDeferConstruction = true;
    auto* Scars = World.SpawnActor<AStormScars>(AStormScars::StaticClass(), FTransform::Identity, Params);
    if (!Scars)
        return;
    Scars->Configure(StormScarsArt::FromCommandLine(FCommandLine::Get()));
    Scars->FinishSpawning(FTransform::Identity);
}

void UStormScarsFeature::HorseReady(AHorseRunner& Horse) { AddReplicatedComponent<UStormScarsRider>(Horse); }

namespace
{
// StormScars.Event <kind> [intensity] [variant]: the server stages a hazard; a client asks the server,
// which accepts only with -StormScarsTestEvents.
FAutoConsoleCommandWithWorldAndArgs GStormScarsEvent(
    TEXT("StormScars.Event"), TEXT("Stage a hazard: flood, drought, surge, lightning, gale, tornado, fire or landslide [intensity 0-1] [variant]."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
        if (Args.IsEmpty())
            return;
        const std::optional<stormscars::Hazard> Kind = stormscars::hazardFrom(TCHAR_TO_UTF8(*Args[0].ToLower()));
        if (!Kind)
            return;
        const float Intensity = Args.Num() > 1 ? FCString::Atof(*Args[1]) : 1.f;
        uint8 Variant = 0;
        for (uint8 V = 0; Args.Num() > 2 && V < uint8(stormscars::Variant::Count); ++V)
            if (Args[2].Equals(UTF8_TO_TCHAR(stormscars::variantName(stormscars::Variant(V))), ESearchCase::IgnoreCase))
                Variant = V;
        AStormScars* Scars = AStormScars::Find(World);
        if (Scars && Scars->HasAuthority())
        {
            stormscars::Event E;
            E.kind = *Kind, E.variant = stormscars::Variant(Variant), E.origin = stormscars::Origin::Test, E.radius = 0;
            E.intensity = int32(FMath::Clamp(Intensity, 0.f, 1.f) * 1000);
            Scars->Propose(E);
            return;
        }
        for (TActorIterator<AHorseRunner> It(World); It; ++It)
            if (It->IsLocallyControlled())
                if (UStormScarsRider* Rider = It->FindComponentByClass<UStormScarsRider>())
                    Rider->ServerTestEvent(uint8(*Kind), Variant, Intensity, FVector2D::ZeroVector, 0, 0);
    }));

// StormScars.Advance [hours]: the hazard clock moves on (default 1 hour).
FAutoConsoleCommandWithWorldAndArgs GStormScarsAdvance(
    TEXT("StormScars.Advance"), TEXT("Advance the hazard clock by N hours (default 1)."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
        const int32 Hours = Args.Num() ? FMath::Clamp(FCString::Atoi(*Args[0]), 1, 2000) : 1;
        AStormScars* Scars = AStormScars::Find(World);
        if (Scars && Scars->HasAuthority())
            return Scars->AdvanceHours(uint32(Hours));
        for (TActorIterator<AHorseRunner> It(World); It; ++It)
            if (It->IsLocallyControlled())
                if (UStormScarsRider* Rider = It->FindComponentByClass<UStormScarsRider>())
                    Rider->ServerTestAdvance(Hours);
    }));

// StormScars.Readout: the ledger, the travel report and the scars on this peer.
FAutoConsoleCommandWithWorldAndArgs GStormScarsReadout(
    TEXT("StormScars.Readout"), TEXT("Log the hazards, what they left and which ways across changed."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World) {
        const AStormScars* Scars = AStormScars::Find(World);
        if (!Scars || !Scars->IsReady())
            return;
        for (const stormscars::Event& E : Scars->CurrentLedger().events)
        {
            const stormscars::Moment M = stormscars::momentAt(E, Scars->HourNow());
            UE_LOG(LogTemp, Display, TEXT("StormScars %u: %s (%s, %s) at (%.0f, %.0f) radius %.0f, hour %u, %s"), E.seq, UTF8_TO_TCHAR(stormscars::hazardName(E.kind)),
                   UTF8_TO_TCHAR(stormscars::variantName(E.variant)), UTF8_TO_TCHAR(stormscars::originName(E.origin)), E.cx(), E.cy(), E.r(), E.hour,
                   UTF8_TO_TCHAR(stormscars::phaseName(M.phase)));
        }
        UE_LOG(LogTemp, Display, TEXT("StormScars hour %.2f, %d pieces: %s"), Scars->HourNow(), int32(Scars->Scars().size()),
               *StormScarsArt::Text(Scars->TravelNow().summary()));
    }));
} // namespace
