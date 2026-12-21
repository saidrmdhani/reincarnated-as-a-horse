#include "Features/Succession/SuccessionActor.h"

#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/BiomeRecipes/BiomeRecipesActor.h"
#include "Features/GenerationField/GenerationField.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

namespace
{
UStaticMesh* SuccessionLoadMesh(const TCHAR* Path) { return LoadObject<UStaticMesh>(nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet); }

FString SuccessionText(const std::string& Text) { return UTF8_TO_TCHAR(Text.c_str()); }

// Placeholder tints until every stage has art: living green, dry straw, dead grey, charred black.
FLinearColor SuccessionLookColour(succession::Look Look, bool bConifer)
{
    switch (Look)
    {
    case succession::Look::Dry: return FLinearColor(0.32f, 0.26f, 0.09f);
    case succession::Look::Dead: return FLinearColor(0.2f, 0.18f, 0.16f);
    case succession::Look::Charred: return FLinearColor(0.03f, 0.03f, 0.03f);
    case succession::Look::Fungal: return FLinearColor(0.22f, 0.15f, 0.08f);
    case succession::Look::Grazed: return FLinearColor(0.12f, 0.2f, 0.05f);
    case succession::Look::Fresh: return FLinearColor(0.2f, 0.4f, 0.08f);
    default: return bConifer ? FLinearColor(0.02f, 0.12f, 0.08f) : FLinearColor(0.08f, 0.25f, 0.04f);
    }
}

void SuccessionStamp(succession::Ledger& L, uint32 At, succession::Disturbance D)
{
    const uint32 Now = L.season;
    L.season = At;
    L.disturb(D);
    L.season = Now;
}
} // namespace

succession::Registry& SuccessionArt::Registry()
{
    static succession::Registry Stock = succession::stock();
    return Stock;
}

SuccessionArt::FStart SuccessionArt::FromCommandLine(const TCHAR* CommandLine)
{
    FStart Out;
    int32 Value = 0;
    if (FParse::Value(CommandLine, TEXT("SuccessionRoute="), Value))
        Out.bRoute = Value != 0;
    if (FParse::Value(CommandLine, TEXT("SuccessionSeasons="), Value))
        Out.Seasons = uint32(FMath::Clamp(Value, 0, int32(succession::kMaxSeason)));
    FParse::Value(CommandLine, TEXT("SuccessionScenario="), Out.Scenario);
    float Seconds = 0;
    if (FParse::Value(CommandLine, TEXT("SuccessionSeasonSeconds="), Seconds))
        Out.SeasonSeconds = FMath::Max(0.f, Seconds);
    Out.bSave = !FParse::Param(CommandLine, TEXT("SuccessionNoSave"));
    FParse::Value(CommandLine, TEXT("SuccessionFile="), Out.File);
    return Out;
}

succession::Settings SuccessionArt::SettingsFor(bool bRoute) { return bRoute ? succession::route() : succession::Settings{}; }

std::function<void(succession::Settings&, const genfield::Field&)>& SuccessionArt::SettingsHook()
{
    static std::function<void(succession::Settings&, const genfield::Field&)> Hook;
    return Hook;
}

std::vector<std::string>& SuccessionArt::ClaimedFamilies()
{
    static std::vector<std::string> Claimed;
    return Claimed;
}

succession::Ledger SuccessionArt::StartLedger(const FStart& Start, uint64 Seed, const genfield::Layout& Layout)
{
    succession::Ledger L;
    L.seed = Seed;
    uint32 Seasons = Start.Seasons;
    const bool bDrought = Start.Scenario.Equals(TEXT("Drought"), ESearchCase::IgnoreCase) || Start.Scenario.Equals(TEXT("History"), ESearchCase::IgnoreCase);
    const bool bStorm = Start.Scenario.Equals(TEXT("Storm"), ESearchCase::IgnoreCase) || Start.Scenario.Equals(TEXT("History"), ESearchCase::IgnoreCase);
    if (bDrought)
    {
        // Two dry years, then recovery: the meadow loses plants and recolonises.
        L.addSpell({4, 12, -0.4, 0.05});
        Seasons = FMath::Max(Seasons, 20u);
    }
    if (bStorm)
    {
        // A gale fells the woodland (patch 1) and fire burns the scrub (patch 3).
        succession::Disturbance Gale;
        Gale.kind = succession::Disturb::Windthrow, Gale.x = Layout.originX + 1500, Gale.y = Layout.originY + 500, Gale.radius = 700;
        Gale.intensity = 1, Gale.heading = 90;
        SuccessionStamp(L, 4, Gale);
        succession::Disturbance Fire;
        Fire.kind = succession::Disturb::Burn, Fire.x = Layout.originX + 3500, Fire.y = Layout.originY + 500, Fire.radius = 600;
        Fire.intensity = 0.85;
        SuccessionStamp(L, 6, Fire);
        Seasons = FMath::Max(Seasons, 12u);
    }
    L.season = FMath::Min(Seasons, succession::kMaxSeason);
    return L;
}

ASuccession::ASuccession()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickInterval = 0.2f;
    USceneComponent* Origin = CreateDefaultSubobject<USceneComponent>(TEXT("Origin"));
    // Static, so the static solids can attach to it.
    Origin->SetMobility(EComponentMobility::Static);
    SetRootComponent(Origin);
}

void ASuccession::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(ASuccession, bRoute, COND_InitialOnly);
    DOREPLIFETIME(ASuccession, Season);
    DOREPLIFETIME(ASuccession, Spells);
    DOREPLIFETIME(ASuccession, Disturbances);
    DOREPLIFETIME(ASuccession, Removals);
    DOREPLIFETIME(ASuccession, ServerLedgerDigest);
    DOREPLIFETIME(ASuccession, ServerDigest);
    DOREPLIFETIME(ASuccession, ServerDigestLedger);
}

ASuccession* ASuccession::Find(const UWorld* World)
{
    if (!World)
        return nullptr;
    TActorIterator<ASuccession> It(const_cast<UWorld*>(World));
    return It ? *It : nullptr;
}

void ASuccession::Configure(const SuccessionArt::FStart& InStart)
{
    Start = InStart;
    bRoute = InStart.bRoute;
}

void ASuccession::LoadOrStart(const AGenerationField& Field)
{
    bLoaded = true;
    const genfield::Field& Def = Field.Definition();
    LedgerPath = !Start.File.IsEmpty() ? Start.File : FPaths::ProjectSavedDir() / FString::Printf(TEXT("Succession-%llu.txt"), (unsigned long long)Def.seed);
    RemovedPath = LedgerPath + TEXT(".removed");
    // A crash inside Move (which deletes before it renames) can leave only the new .tmp, complete.
    const FString LedgerTmp = LedgerPath + TEXT(".tmp");
    if (Start.bSave && !IFileManager::Get().FileExists(*LedgerPath) && IFileManager::Get().FileExists(*LedgerTmp))
    {
        UE_LOG(LogTemp, Warning, TEXT("Succession ledger: %s is missing; trying the unfinished save %s"), *LedgerPath, *LedgerTmp);
        IFileManager::Get().Move(*LedgerPath, *LedgerTmp, true);
    }
    if (Start.bSave && IFileManager::Get().FileExists(*LedgerPath))
    {
        FString LedgerText, RemovedText;
        FFileHelper::LoadFileToString(LedgerText, *LedgerPath);
        FFileHelper::LoadFileToString(RemovedText, *RemovedPath);
        std::string Why, Note;
        if (std::optional<succession::Ledger> Loaded =
                succession::loadLedger(TCHAR_TO_UTF8(*LedgerText), TCHAR_TO_UTF8(*RemovedText), Def.seed, &Why, &Note))
        {
            Ledger = std::move(*Loaded);
            UE_LOG(LogTemp, Display, TEXT("Succession ledger: loaded season %u, %d disturbances, %d removed from %s"), Ledger.season,
                   int32(Ledger.disturbances.size()), int32(Ledger.removals.size()), *LedgerPath);
            // The ledger is the record; Publish rewrites the removed-plant index from it.
            if (!Note.empty())
                UE_LOG(LogTemp, Warning, TEXT("Succession ledger: %s; rewriting it from the ledger"), *SuccessionText(Note));
            return;
        }
        // Refused whole: keep the files for inspection and start fresh.
        UE_LOG(LogTemp, Warning, TEXT("Succession ledger: refused %s (%s); moved to .refused and starting fresh"), *LedgerPath, *SuccessionText(Why));
        IFileManager::Get().Move(*(LedgerPath + TEXT(".refused")), *LedgerPath, true);
        IFileManager::Get().Move(*(RemovedPath + TEXT(".refused")), *RemovedPath, true);
    }
    Ledger = SuccessionArt::StartLedger(Start, Def.seed, Def.layout);
    UE_LOG(LogTemp, Display, TEXT("Succession ledger: started at season %u%s%s"), Ledger.season, Start.Scenario.IsEmpty() ? TEXT("") : TEXT(", scenario "),
           *Start.Scenario);
}

void ASuccession::Publish()
{
    Season = int32(Ledger.season);
    Spells.Reset();
    for (const succession::Spell& S : Ledger.spells)
        Spells.Add({int32(S.from), int32(S.to), S.moisture, S.warmth});
    Disturbances.Reset();
    for (const succession::Disturbance& D : Ledger.disturbances)
        Disturbances.Add({uint8(D.kind), int32(D.season), D.x, D.y, D.radius, D.intensity, D.heading});
    Removals.Reset();
    for (const succession::Removal& R : Ledger.removals)
        Removals.Add({R.id, int32(R.tile.x), int32(R.tile.y), int32(R.season)});
    ServerLedgerDigest = Ledger.digest();
    ForceNetUpdate();
    if (!Start.bSave || !bLoaded)
        return;
    // Each file is written to .tmp and moved over the old one, the ledger first. The ledger is the
    // record: after a crash between the moves, the load keeps it and rewrites the removed-plant
    // index; after a crash inside a move, the complete .tmp is picked up.
    const FString Tmp = LedgerPath + TEXT(".tmp"), RemovedTmp = RemovedPath + TEXT(".tmp");
    const bool bWrote = FFileHelper::SaveStringToFile(SuccessionText(succession::saveLedger(Ledger)), *Tmp) &&
                        IFileManager::Get().Move(*LedgerPath, *Tmp, true) &&
                        FFileHelper::SaveStringToFile(SuccessionText(succession::saveRemoved(Ledger)), *RemovedTmp) &&
                        IFileManager::Get().Move(*RemovedPath, *RemovedTmp, true);
    UE_LOG(LogTemp, Display, TEXT("Succession ledger: %s season %u, %d disturbances, %d removed"), bWrote ? TEXT("saved") : TEXT("could not save"),
           Ledger.season, int32(Ledger.disturbances.size()), int32(Ledger.removals.size()));
}

bool ASuccession::ReadReplicated(uint64 Seed)
{
    if (ServerLedgerDigest == 0)
        return false;
    succession::Ledger L;
    L.seed = Seed;
    for (const FSuccessionSpellRep& S : Spells)
        L.addSpell({uint32(FMath::Max(S.From, 0)), uint32(FMath::Max(S.To, 0)), S.Moisture, S.Warmth});
    for (const FSuccessionDisturbanceRep& D : Disturbances)
    {
        succession::Disturbance Out;
        Out.kind = succession::Disturb(D.Kind), Out.x = D.X, Out.y = D.Y, Out.radius = D.Radius, Out.intensity = D.Intensity, Out.heading = D.Heading;
        SuccessionStamp(L, uint32(FMath::Max(D.Season, 0)), Out);
    }
    for (const FSuccessionRemovalRep& R : Removals)
    {
        L.season = uint32(FMath::Max(R.Season, 0));
        L.remove(R.Id, {R.TileX, R.TileY});
    }
    L.season = uint32(FMath::Max(Season, 0));
    if (L.digest() != ServerLedgerDigest)
        return false; // Part of an update has arrived; wait for the rest.
    if (L.digest() != Ledger.digest())
        Ledger = std::move(L);
    return true;
}

void ASuccession::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!bWaiting)
    {
        if (AGenerationField* Field = AGenerationField::Find(GetWorld()))
            bWaiting = true, Ground = Field;
        return;
    }
    const AGenerationField* Field = Ground.Get();
    if (!Field || !Field->IsBuilt())
        return;
    if (HasAuthority())
    {
        if (!bLoaded)
        {
            LoadOrStart(*Field);
            Publish();
        }
        if (Start.SeasonSeconds > 0 && (SeasonClock += DeltaSeconds) >= Start.SeasonSeconds)
        {
            SeasonClock = 0;
            AdvanceSeasons(1);
        }
    }
    else if (!ReadReplicated(Field->Definition().seed))
        return;
    if (Pending && Pending->Task.IsCompleted())
    {
        FPending Done = MoveTemp(*Pending);
        Pending.Reset();
        AppliedField = Done.Field;
        BuiltLedger = Done.LedgerDigest;
        Apply(MoveTemp(const_cast<std::vector<succession::PatchLife>&>(Done.Task.GetResult())), Done.Seed);
    }
    // History moved or the ground changed: grow again. The old pieces stay until the new ones exist.
    if (Ledger.digest() != PlannedLedger || Field->Checksum() != PlannedField)
        Plan(*Field);
}

void ASuccession::Plan(const AGenerationField& Field)
{
    const genfield::Field Def = Field.Definition();
    const succession::Registry Registry = SuccessionArt::Registry();
    succession::Settings Settings = SuccessionArt::SettingsFor(bRoute);
    if (const auto& Hook = SuccessionArt::SettingsHook())
        Hook(Settings, Def);
    const succession::Ledger Copy = Ledger;
    PlannedLedger = Ledger.digest();
    PlannedField = Field.Checksum();
    // A newer plan replaces any pending one; the older task finishes on its own and is dropped.
    FPending Next;
    Next.Seed = Def.seed;
    Next.Field = PlannedField;
    Next.LedgerDigest = PlannedLedger;
    Next.Task = UE::Tasks::Launch(
        UE_SOURCE_LOCATION,
        [Def, Registry, Settings, Copy] {
            succession::Grower Grower(Def, Registry, Settings, Copy);
            std::vector<succession::PatchLife> Lives;
            for (int64_t Y = 0; Y < Def.layout.patchesY; ++Y)
                for (int64_t X = 0; X < Def.layout.patchesX; ++X)
                    Lives.push_back(Grower.grow({X, Y}));
            return Lives;
        },
        UE::Tasks::ETaskPriority::BackgroundNormal);
    Pending.Emplace(MoveTemp(Next));
}

void ASuccession::AddSolid(const biome::Solid& S)
{
    const biome::Body& B = S.body;
    // Horses stand on logs and stumps, and character movement replicates what a horse stands on.
    // Every peer names a solid the same, from the field and its id, and marks it net-addressable,
    // so a base sent by the server resolves on clients.
    const FName Name(*FString::Printf(TEXT("SuccessionSolid_%08x_%016llx"), uint32(AppliedField), (unsigned long long)S.id));
    UShapeComponent* Shape = nullptr;
    if (B.kind == biome::Body::Sphere)
    {
        auto* Sphere = NewObject<USphereComponent>(this, Name);
        Sphere->InitSphereRadius(float(B.ex));
        Shape = Sphere;
    }
    else if (B.kind == biome::Body::Box)
    {
        auto* Box = NewObject<UBoxComponent>(this, Name);
        Box->InitBoxExtent(FVector(B.ex, B.ey, B.ez));
        Shape = Box;
    }
    else
    {
        auto* Capsule = NewObject<UCapsuleComponent>(this, Name);
        Capsule->InitCapsuleSize(float(B.ex), float(B.ez));
        Shape = Capsule;
    }
    Shape->SetMobility(EComponentMobility::Static);
    Shape->SetupAttachment(GetRootComponent());
    Shape->SetRelativeLocationAndRotation(FVector(B.x, B.y, B.z), FRotator(0, B.yaw, 0));
    Shape->SetCollisionProfileName(TEXT("BlockAll"));
    Shape->SetGenerateOverlapEvents(false);
    Shape->SetNetAddressable();
    if (S.layer == biome::Rocks)
        Shape->CanCharacterStepUpOn = ECB_No;
    else
        Shape->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore); // As in the woodland: the camera passes trunks.
    Shape->SetHiddenInGame(true);
    Shape->RegisterComponent();
    Solids.Add(Shape);
}

UHierarchicalInstancedStaticMeshComponent* ASuccession::Batch(UStaticMesh* Mesh, biome::Layer Layer, const FLinearColor* Colour)
{
    auto* Instances = NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
    Instances->SetupAttachment(GetRootComponent());
    Instances->SetStaticMesh(Mesh);
    Instances->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    const bool bTall = Layer == biome::Trees || Layer == biome::Rocks || Layer == biome::Deadwood;
    const float Cull = Layer == biome::Trees ? TreeCull : Layer == biome::Understory ? UnderstoryCull : GroundCull;
    Instances->SetCullDistances(int32(Cull * 0.8f), int32(Cull));
    // Only tall pieces cast shadows, so grass and shrubs never darken the legs.
    Instances->SetCastShadow(bTall);
    Instances->bAffectDistanceFieldLighting = false;
    Instances->WorldPositionOffsetDisableDistance = int32(WindEnd);
    if (Colour)
    {
        UMaterialInterface* Base =
            LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"), nullptr, LOAD_NoWarn | LOAD_Quiet);
        if (auto* Tinted = UMaterialInstanceDynamic::Create(Base, this))
        {
            Tinted->SetVectorParameterValue(TEXT("Color"), *Colour);
            Instances->SetMaterial(0, Tinted);
        }
    }
    Instances->RegisterComponent();
    Batches.Add(Instances);
    return Instances;
}

void ASuccession::Apply(std::vector<succession::PatchLife>&& Lives, uint64 Seed)
{
    if (!bBuilt && (ABiomeRecipes::Find(GetWorld())))
        UE_LOG(LogTemp, Warning, TEXT("Succession: BiomeRecipes is also enabled; its pieces will overlap the living surface"));
    // A rebuild: the old pieces go only now, in the same frame the new ones arrive.
    for (UShapeComponent* Old : Solids)
        if (Old)
        {
            Old->Rename(nullptr, nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
            Old->DestroyComponent();
        }
    for (UHierarchicalInstancedStaticMeshComponent* Old : Batches)
        if (Old)
            Old->DestroyComponent();
    Solids.Reset();
    Batches.Reset();
    Grown = MoveTemp(Lives);
    uint64 Digest = genfield::mix(Seed ^ Grown.size());
    int32 Trees = 0, Cover = 0, Logs = 0, Gone = 0, Lost = 0;
    FString Biomes;
    const succession::Registry& Registry = SuccessionArt::Registry();
    for (const succession::PatchLife& Life : Grown)
    {
        if (!Life.ok())
        {
            UE_LOG(LogTemp, Error, TEXT("Succession patch %lld,%lld: %s"), (long long)Life.patch.x, (long long)Life.patch.y, *SuccessionText(Life.error));
            continue;
        }
        Digest = genfield::mix(Digest ^ Life.digest(Seed));
        for (const biome::Solid& S : Life.solids)
            AddSolid(S);
        Trees += int32(Life.trees.size()), Cover += int32(Life.cover.size()), Logs += int32(Life.logs), Gone += int32(Life.gone), Lost += int32(Life.lost);
        if (Life.founding >= 0 && size_t(Life.founding) < Registry.biomes.size() && Life.biome >= 0 && size_t(Life.biome) < Registry.biomes.size())
            Biomes += FString::Printf(TEXT("%s%s%s"), Biomes.IsEmpty() ? TEXT("") : TEXT(", "), *SuccessionText(Registry.biomes[size_t(Life.founding)].name),
                                      Life.biome == Life.founding ? TEXT("") : *FString::Printf(TEXT(" (now %s)"), *SuccessionText(Registry.biomes[size_t(Life.biome)].name)));
    }
    LocalDigest = Digest;
    if (HasAuthority())
    {
        ServerDigest = LocalDigest;
        ServerDigestLedger = BuiltLedger;
        ForceNetUpdate();
    }

    const bool bRenders = GetNetMode() != NM_DedicatedServer && FApp::CanEverRender();
    int32 Placeholders = 0;
    if (bRenders)
    {
        UStaticMesh* Tuft = SuccessionLoadMesh(TEXT("/Game/Features/PineValley/Tuft.Tuft"));
        UStaticMesh* Sphere = SuccessionLoadMesh(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
        UStaticMesh* Cube = SuccessionLoadMesh(TEXT("/Engine/BasicShapes/Cube.Cube"));
        UStaticMesh* Cylinder = SuccessionLoadMesh(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
        UStaticMesh* Cone = SuccessionLoadMesh(TEXT("/Engine/BasicShapes/Cone.Cone"));
        const FLinearColor Stone(0.25f, 0.24f, 0.22f), Bark(0.12f, 0.06f, 0.03f);
        // Gather each named batch across patches, so one mesh and look is one component.
        TMap<FString, TArray<FTransform>> Gathered;
        TMap<FString, const succession::Batch*> Sample;
        // Living trees of families a sibling draws itself (SuccessionArt::ClaimedFamilies).
        TSet<uint64> Claimed;
        if (!SuccessionArt::ClaimedFamilies().empty())
            for (const succession::PatchLife& Life : Grown)
                for (const succession::Tree& T : Life.trees)
                    if (succession::living(T.stage) && T.family < Registry.families.size())
                        for (const std::string& Name : SuccessionArt::ClaimedFamilies())
                            if (Registry.families[T.family].name == Name)
                                Claimed.Add(T.id);
        for (const succession::PatchLife& Life : Grown)
            for (const succession::Batch& B : Life.batches)
            {
                const FString Name = SuccessionText(B.name);
                Sample.FindOrAdd(Name) = &B;
                TArray<FTransform>& Into = Gathered.FindOrAdd(Name);
                for (const biome::Placed& P : B.items)
                    if (B.source != biome::Source::Woods || !Claimed.Contains(P.id))
                        Into.Emplace(FRotator(0, P.yaw, 0), FVector(P.x, P.y, P.z - (B.source == biome::Source::Meadow ? 1 : 0)),
                                 FVector(P.scale[0], P.scale[1], P.scale[2]));
            }
        for (const TPair<FString, TArray<FTransform>>& Entry : Gathered)
        {
            if (Entry.Value.IsEmpty())
                continue; // Every instance belongs to a claimed family.
            const succession::Batch& B = *Sample[Entry.Key];
            const bool bLiving = B.look == succession::Look::Living;
            // Imported meshes draw living plants; other looks need tinted placeholders until art for
            // every stage exists.
            if (bLiving)
                if (UStaticMesh* Mesh = SuccessionLoadMesh(*BiomeRecipesArt::MeshPath(B.asBiome())))
                {
                    Batch(Mesh, B.layer, nullptr)->AddInstances(Entry.Value, false, true);
                    continue;
                }
            ++Placeholders;
            if (B.source == biome::Source::Meadow)
            {
                // Grass uses Pine Valley's tuft; flowers stay hidden until their clumps are imported.
                if (B.layer == biome::Grass && Tuft)
                {
                    const FLinearColor Tint = SuccessionLookColour(B.look, false);
                    Batch(Tuft, B.layer, bLiving ? nullptr : &Tint)->AddInstances(Entry.Value, false, true);
                }
                continue;
            }
            if (B.source == biome::Source::Rocks)
            {
                const rocks::Size M = rocks::kModelled[B.kind % rocks::ShapeCount];
                const bool bRound = B.kind == rocks::Pebble || B.kind == rocks::Cobble || B.kind == rocks::Boulder;
                TArray<FTransform> Shapes;
                for (FTransform T : Entry.Value)
                {
                    const FVector S = T.GetScale3D();
                    T.SetScale3D(FVector(S.X * M.x, S.Y * M.y, S.Z * M.z) / 100);
                    T.AddToTranslation(FVector(0, 0, S.Z * M.z / 2));
                    Shapes.Add(T);
                }
                if (UStaticMesh* Mesh = bRound ? Sphere : Cube)
                    Batch(Mesh, B.layer, &Stone)->AddInstances(Shapes, false, true);
                continue;
            }
            const auto Kind = woods::Kind(B.kind);
            const woods::Shape& S = woods::shape(Kind);
            TArray<FTransform> Trunks, Crowns;
            for (const FTransform& T : Entry.Value)
            {
                const FVector Scale = T.GetScale3D();
                const FVector Base = T.GetLocation();
                if (Kind == woods::FallenLog)
                {
                    Trunks.Emplace(FRotator(90, T.Rotator().Yaw, 0).Quaternion(), Base + FVector(0, 0, S.trunkRadius * Scale.X),
                                   FVector(2 * S.trunkRadius * Scale.X / 100, 2 * S.trunkRadius * Scale.X / 100, S.height * Scale.Z / 100));
                    continue;
                }
                const double TrunkHeight = Kind == woods::Stump ? S.height : S.crownBase + 0.3 * (S.height - S.crownBase);
                if (S.trunkRadius > 0)
                    Trunks.Emplace(FQuat::Identity, Base + FVector(0, 0, TrunkHeight * Scale.Z / 2),
                                   FVector(2 * S.trunkRadius * FMath::Sqrt(Scale.Z) / 100, 2 * S.trunkRadius * FMath::Sqrt(Scale.Z) / 100,
                                           TrunkHeight * Scale.Z / 100));
                if (Kind != woods::Stump)
                    Crowns.Emplace(FQuat::Identity, Base + FVector(0, 0, (S.crownBase + (S.height - S.crownBase) / 2) * Scale.Z),
                                   FVector(2 * S.crownRadius * Scale.X / 100, 2 * S.crownRadius * Scale.Y / 100, (S.height - S.crownBase) * Scale.Z / 100));
            }
            const FLinearColor BarkTint = B.look == succession::Look::Living || B.look == succession::Look::Fresh ? Bark : SuccessionLookColour(B.look, false);
            const FLinearColor CrownTint = SuccessionLookColour(B.look, Kind <= woods::LeaningFir);
            if (!Trunks.IsEmpty() && Cylinder)
                Batch(Cylinder, B.layer, &BarkTint)->AddInstances(Trunks, false, true);
            if (!Crowns.IsEmpty() && Cone)
                Batch(Cone, B.layer, &CrownTint)->AddInstances(Crowns, false, true);
        }
    }
    bBuilt = true;
    UE_LOG(LogTemp, Display, TEXT("Succession built: season %u, %d patches (%s), trees %d, cover %d, logs %d, gone %d, lost %d; %d solids, ledger %016llx, digest %016llx on %s%s"),
           Ledger.season, int32(Grown.size()), *Biomes, Trees, Cover, Logs, Gone, Lost, Solids.Num(), (unsigned long long)BuiltLedger,
           (unsigned long long)LocalDigest, GetNetMode() == NM_Client ? TEXT("client") : TEXT("server"),
           !bRenders ? TEXT("") : Placeholders ? TEXT(", placeholder shapes for missing meshes and stages") : TEXT(", imported meshes"));
}

bool ASuccession::TryGraze(const FVector& Muzzle, FString& Why, uint64& Eaten)
{
    Eaten = 0;
    const AGenerationField* Field = Ground.Get();
    if (!HasAuthority() || !bLoaded || !Field)
        return Why = TEXT("the living surface is not ready"), false;
    // Judge the bite against plants grown from this very ledger, never an older build.
    if (!bBuilt || BuiltLedger != Ledger.digest())
        return Why = TEXT("the living surface is still growing"), false;
    std::vector<const succession::PatchLife*> Refs;
    for (const succession::PatchLife& Life : Grown)
        Refs.push_back(&Life);
    const succession::GrazeResult Bite = succession::grazeAt(Field->Definition(), Ledger, Refs, Muzzle.X, Muzzle.Y);
    if (!Bite.accepted)
        return Why = SuccessionText(Bite.reason), false;
    if (const std::string Error = succession::Grower::applyGraze(Ledger, Bite); !Error.empty())
        return Why = SuccessionText(Error), false;
    Eaten = Bite.eaten;
    UE_LOG(LogTemp, Display, TEXT("Succession graze at (%.0f, %.0f): season %u, ate %016llx"), Muzzle.X, Muzzle.Y, Ledger.season, (unsigned long long)Eaten);
    Publish();
    return true;
}

bool ASuccession::Disturb(const succession::Disturbance& D, FString& Why)
{
    if (!HasAuthority() || !bLoaded)
        return Why = TEXT("only the server records history, once loaded"), false;
    if (const std::string Error = Ledger.disturb(D); !Error.empty())
        return Why = SuccessionText(Error), false;
    Publish();
    return true;
}

void ASuccession::AdvanceSeasons(uint32 Seasons)
{
    if (!HasAuthority() || !bLoaded)
        return;
    if (const std::string Error = Ledger.advance(Seasons); !Error.empty())
    {
        UE_LOG(LogTemp, Warning, TEXT("Succession: %s"), *SuccessionText(Error));
        return;
    }
    Publish();
}

USuccessionGrazer::USuccessionGrazer() { PrimaryComponentTick.bCanEverTick = true; }

void USuccessionGrazer::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(USuccessionGrazer, Accepted);
    DOREPLIFETIME(USuccessionGrazer, Refused);
}

FVector USuccessionGrazer::Muzzle() const
{
    const AActor* Horse = GetOwner();
    return Horse ? Horse->GetActorLocation() + Horse->GetActorForwardVector() * 90 : FVector::ZeroVector;
}

const TCHAR* USuccessionGrazer::Refusal(double Slack) const
{
    const auto* Horse = Cast<AHorseRunner>(GetOwner());
    if (!Horse)
        return TEXT("no horse");
    if (Horse->GetCharacterMovement() && Horse->GetCharacterMovement()->IsFalling())
        return TEXT("cannot graze in the air");
    if (Horse->GetVelocity().Size2D() > AHorseRunner::GaitSpeed(EHorseGait::Walk) * (1.1 + Slack))
        return TEXT("too fast to graze: walk or stop first");
    return nullptr;
}

void USuccessionGrazer::RequestGraze()
{
    if (const TCHAR* Why = Refusal())
    {
        LastAnswer = Why;
        UE_LOG(LogTemp, Display, TEXT("Succession graze refused here: %s"), Why);
        return;
    }
    ServerGraze();
}

void USuccessionGrazer::ServerGraze_Implementation()
{
    FString Why;
    uint64 Eaten = 0;
    bool bOk = false;
    const double Now = GetWorld()->GetTimeSeconds();
    if (const TCHAR* Local = Refusal(0.3))
        Why = Local;
    else if (Now - LastBite < SuccessionChewSeconds)
        Why = TEXT("still chewing the last bite");
    else if (ASuccession* Surface = ASuccession::Find(GetWorld()))
        bOk = Surface->TryGraze(Muzzle(), Why, Eaten);
    else
        Why = TEXT("there is no living surface here");
    ++(bOk ? Accepted : Refused);
    if (bOk)
        LastBite = Now;
    GetOwner()->ForceNetUpdate();
    ClientAnswer(bOk, Why, Eaten);
}

void USuccessionGrazer::ClientAnswer_Implementation(bool bAccepted, const FString& Reason, uint64 Eaten)
{
    LastAnswer = bAccepted ? FString(TEXT("grazed")) : Reason;
    LastEaten = Eaten;
    ++Answers;
    UE_LOG(LogTemp, Display, TEXT("Succession graze %s%s%s"), bAccepted ? TEXT("accepted") : TEXT("refused: "), bAccepted ? TEXT("") : *Reason,
           Eaten ? *FString::Printf(TEXT(", ate %016llx"), (unsigned long long)Eaten) : TEXT(""));
}

void USuccessionGrazer::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    const auto* Horse = Cast<AHorseRunner>(GetOwner());
    if (Horse && Horse->IsLocallyControlled())
        if (auto* PC = Cast<APlayerController>(Horse->GetController()); PC && !PC->bShowMouseCursor && PC->WasInputKeyJustPressed(EKeys::M))
            RequestGraze();
}

void USuccessionFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_Client)
        return;
    FActorSpawnParameters Params;
    Params.bDeferConstruction = true;
    auto* Surface = World.SpawnActor<ASuccession>(ASuccession::StaticClass(), FTransform::Identity, Params);
    if (!Surface)
        return;
    Surface->Configure(SuccessionArt::FromCommandLine(FCommandLine::Get()));
    Surface->FinishSpawning(FTransform::Identity);
}

void USuccessionFeature::HorseReady(AHorseRunner& Horse) { AddReplicatedComponent<USuccessionGrazer>(Horse); }

namespace
{
// Succession.Advance [N]: the server moves history on N seasons (default 1) and saves.
FAutoConsoleCommandWithWorldAndArgs GSuccessionAdvance(
    TEXT("Succession.Advance"), TEXT("On the server: advance the living surface by N seasons (default 1)."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
        if (ASuccession* Surface = ASuccession::Find(World); Surface && Surface->HasAuthority())
            Surface->AdvanceSeasons(Args.Num() ? uint32(FMath::Clamp(FCString::Atoi(*Args[0]), 1, 400)) : 1u);
    }));

// Succession.Readout: each patch's biome, stages and losses on this peer.
FAutoConsoleCommandWithWorldAndArgs GSuccessionReadout(
    TEXT("Succession.Readout"), TEXT("Logs each patch's biome, tree stages, cover and losses."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World) {
        const ASuccession* Surface = ASuccession::Find(World);
        if (!Surface)
            return;
        const succession::Registry& Registry = SuccessionArt::Registry();
        for (const succession::PatchLife& Life : Surface->Lives())
        {
            if (!Life.ok() || Life.biome < 0 || size_t(Life.biome) >= Registry.biomes.size())
                continue;
            UE_LOG(LogTemp, Display, TEXT("Succession %lld,%lld %s: trees %d (seedling %d, sapling %d, adult %d, old %d, snag %d, log %d, stump %d), cover %d, lost %d, shelter %.0f%%"),
                   (long long)Life.patch.x, (long long)Life.patch.y, *SuccessionText(Registry.biomes[size_t(Life.biome)].name), int32(Life.trees.size()),
                   int32(Life.count(succession::Stage::Seedling)), int32(Life.count(succession::Stage::Sapling)), int32(Life.count(succession::Stage::Adult)),
                   int32(Life.count(succession::Stage::OldCrown)),
                   int32(Life.count(succession::Stage::DeadCrown) + Life.count(succession::Stage::CharredSnag) + Life.count(succession::Stage::HollowSnag)),
                   int32(Life.logs), int32(Life.count(succession::Stage::NurseStump) + Life.stumpsForLogs), int32(Life.cover.size()), int32(Life.lost),
                   100 * Life.shelter);
        }
    }));
} // namespace
