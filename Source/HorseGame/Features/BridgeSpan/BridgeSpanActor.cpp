#include "Features/BridgeSpan/BridgeSpanActor.h"

#include "Components/BoxComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/BiomeRecipes/BiomeRecipesActor.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/StreamFord/StreamFordActor.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

BridgeSpanArt::FRequest BridgeSpanArt::FromCommandLine(const TCHAR* CommandLine)
{
    FRequest Out;
    FParse::Value(CommandLine, TEXT("BridgeSpanDownstream="), Out.Downstream);
    FParse::Value(CommandLine, TEXT("BridgeSpanLook="), Out.Look);
    FParse::Value(CommandLine, TEXT("BridgeSpanFile="), Out.File);
    FParse::Value(CommandLine, TEXT("BridgeSpanStorms="), Out.StormChance);
    FParse::Value(CommandLine, TEXT("BridgeSpanDamageAfter="), Out.DamageAfter);
    FParse::Value(CommandLine, TEXT("BridgeSpanCover="), Out.Cover);
    Out.bTestEvents = FParse::Param(CommandLine, TEXT("BridgeSpanTestEvents"));
    Out.bNoSave = FParse::Param(CommandLine, TEXT("BridgeSpanNoSave"));
    Out.StormChance = FMath::Clamp(Out.StormChance, 0.f, 1.f);
    return Out;
}

bridgespan::Design BridgeSpanArt::DesignFor(const FRequest& Request)
{
    bridgespan::Design D;
    D.downstream = Request.Downstream;
    return D;
}

FTransform BridgeSpanArt::ToTransform(const bridgespan::Box& Box)
{
    // bridgespan::Box uses Unreal's rotation order: yaw, then pitch raising local +X, then roll.
    return FTransform(FRotator(Box.pitch, Box.yaw, Box.roll), FVector(Box.x, Box.y, Box.z));
}

FName BridgeSpanArt::PartName(const bridgespan::Part& Part)
{
    return FName(*FString::Printf(TEXT("BridgeSpan_%s_%016llx"), UTF8_TO_TCHAR(bridgespan::kindName(Part.kind)), static_cast<unsigned long long>(Part.id)));
}

FLinearColor BridgeSpanArt::TintColour(uint8 Tint)
{
    // Broad, low-poly diorama colours: warm timber against the meadow, pale stone, a lantern glow.
    switch (Tint)
    {
    case bridgespan::TimberLight:
        return FLinearColor(0.46f, 0.28f, 0.13f);
    case bridgespan::TimberMid:
        return FLinearColor(0.33f, 0.19f, 0.08f);
    case bridgespan::TimberDark:
        return FLinearColor(0.18f, 0.10f, 0.05f);
    case bridgespan::Weathered:
        return FLinearColor(0.30f, 0.26f, 0.21f);
    case bridgespan::Stone:
        return FLinearColor(0.52f, 0.50f, 0.46f);
    case bridgespan::LanternGlow:
        return FLinearColor(1.0f, 0.72f, 0.28f);
    default:
        return FLinearColor(0.08f, 0.08f, 0.09f);
    }
}

FString BridgeSpanArt::PromptFor(bridgespan::Phase Phase)
{
    switch (Phase)
    {
    case bridgespan::Phase::Unbuilt:
        return TEXT("F: build the bridge");
    case bridgespan::Phase::Missing:
        return TEXT("F: repair the bridge");
    default:
        return FString();
    }
}

FString BridgeSpanArt::ResultText(bridgespan::Verdict Verdict, bridgespan::Phase Phase)
{
    switch (Verdict)
    {
    case bridgespan::Verdict::Accepted:
        return Phase == bridgespan::Phase::Missing ? TEXT("The bridge is down") : Phase == bridgespan::Phase::Rebuilt ? TEXT("Bridge repaired")
                                                                                                                       : TEXT("Bridge built");
    case bridgespan::Verdict::Duplicate:
        return TEXT("The bridge already stands");
    case bridgespan::Verdict::NothingToDamage:
        return TEXT("There is no span to damage");
    case bridgespan::Verdict::TooFar:
        return TEXT("Ride to the bridge site first");
    case bridgespan::Verdict::NoSite:
        return TEXT("No bridge site on this field");
    default:
        return TEXT("Refused");
    }
}

TArray<int64> BridgeSpanArt::PackSite(const bridgespan::Site& Site)
{
    TArray<int64> Out;
    for (const int64_t V : Site.pack())
        Out.Add(V);
    return Out;
}

// ---------------------------------------------------------------------------------------------

ABridgeSpanActor::ABridgeSpanActor()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickInterval = 0.1f;
    USceneComponent* Origin = CreateDefaultSubobject<USceneComponent>(TEXT("Origin"));
    // Static, so the static collision boxes can attach to it.
    Origin->SetMobility(EComponentMobility::Static);
    SetRootComponent(Origin);
}

void ABridgeSpanActor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(ABridgeSpanActor, SiteValues);
    DOREPLIFETIME(ABridgeSpanActor, History);
    DOREPLIFETIME_CONDITION(ABridgeSpanActor, Look, COND_InitialOnly);
    DOREPLIFETIME(ABridgeSpanActor, ServerDigest);
}

ABridgeSpanActor* ABridgeSpanActor::Find(const UWorld* World)
{
    if (!World)
        return nullptr;
    TActorIterator<ABridgeSpanActor> It(const_cast<UWorld*>(World));
    return It ? *It : nullptr;
}

void ABridgeSpanActor::Configure(const BridgeSpanArt::FRequest& InRequest)
{
    Request = InRequest;
    Design = BridgeSpanArt::DesignFor(Request);
    Look = Request.Look;
}

int32 ABridgeSpanActor::CountSolids(bridgespan::Kind Kind) const
{
    const FString Prefix = FString::Printf(TEXT("BridgeSpan_%s_"), UTF8_TO_TCHAR(bridgespan::kindName(Kind)));
    int32 N = 0;
    for (const TPair<FName, TObjectPtr<UBoxComponent>>& Entry : Solids)
        N += Entry.Value && Entry.Key.ToString().StartsWith(Prefix);
    return N;
}

uint64 ABridgeSpanActor::NowTick() const
{
    return SessionBase + static_cast<uint64>(FMath::Max(0.0, GetWorld()->GetTimeSeconds()));
}

void ABridgeSpanActor::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    AGenerationField* Field = AGenerationField::Find(GetWorld());
    const UStreamFordFeature* Stream = GetWorld()->GetSubsystem<UStreamFordFeature>();
    if (!Field || !Field->IsBuilt() || !Stream || !Stream->IsReady() || Field->Definition().ground.get() != Stream->GetStream())
        return; // The carved field is not in place yet.
    if (HasAuthority() && !Ledger && !bRefused)
        ServerStart(*Field, *Stream->GetStream());
    if (!Ledger)
        return;
    // A new history, or the field rebuilt under the bridge (a tile reload): place from the current state.
    if (!bPlaced || PlacedLedger != Ledger->digest() || PlacedField != Field->Checksum())
        Place(Field->Definition());
    if (!HasAuthority())
        return;
    if (Request.bTestEvents && Request.DamageAfter >= 0 && !bDamageFired && GetWorld()->GetTimeSeconds() >= Request.DamageAfter)
    {
        bDamageFired = true;
        RequestDamage(bridgespan::Cause::Test, 0);
    }
    if (Request.StormChance > 0)
    {
        DayClock += DeltaSeconds;
        if (DayClock >= 60)
        {
            DayClock -= 60;
            ++Day;
            if (Ledger->state().standing())
                if (const std::optional<bridgespan::Cause> Weather =
                        bridgespan::weather(Field->Definition().seed, Ledger->site(), SessionBase + Day, Request.StormChance))
                    RequestDamage(*Weather, 0);
        }
    }
}

void ABridgeSpanActor::ServerStart(AGenerationField& Field, const stream::Ground& Stream)
{
    const bridgespan::Located Found = bridgespan::locate(Field.Definition(), Stream, Design);
    if (!Found.ok())
    {
        bRefused = true;
        UE_LOG(LogTemp, Error, TEXT("BridgeSpan refused: %s. No bridge on this field."), UTF8_TO_TCHAR(Found.error.c_str()));
        return;
    }
    Ledger.emplace(Found.site);
    // Restore the saved history before any collision exists, so the first parts placed are the
    // restored ones: never the unbuilt site for a frame, never a span that was lost.
    FString Path = SavePath();
    // Import a matching seed-only save. Leave it intact for other sites and older builds.
    const bool bLegacy = !Path.IsEmpty() && Request.File.IsEmpty() && !IFileManager::Get().FileExists(*Path);
    if (bLegacy)
        Path = FPaths::ProjectSavedDir() / FString::Printf(TEXT("BridgeSpan-%llu.txt"), static_cast<unsigned long long>(Field.Definition().seed));
    FString Text;
    if (!Path.IsEmpty() && FFileHelper::LoadFileToString(Text, *Path))
    {
        std::string Why;
        std::optional<bridgespan::Ledger> Loaded = bridgespan::load(TCHAR_TO_UTF8(*Text), Found.site, Field.Definition().seed, &Why);
        if (Loaded)
        {
            Ledger = std::move(Loaded);
            if (bLegacy)
                SaveLedger();
            UE_LOG(LogTemp, Display, TEXT("BridgeSpan loaded %d events from %s"), HistoryLength(), *Path);
        }
        else
        {
            if (bLegacy)
            {
                UE_LOG(LogTemp, Display, TEXT("BridgeSpan skipped legacy %s (%s)"), *Path, UTF8_TO_TCHAR(Why.c_str()));
            }
            else
            {
                // Keep the refused file for inspection instead of overwriting it with the next save.
                const FString Aside = Path + TEXT(".refused");
                IFileManager::Get().Move(*Aside, *Path);
                UE_LOG(LogTemp, Warning, TEXT("BridgeSpan file %s refused (%s); moved to %s, starting unbuilt"), *Path, UTF8_TO_TCHAR(Why.c_str()), *Aside);
            }
        }
    }
    else
        UE_LOG(LogTemp, Display, TEXT("BridgeSpan: no saved history (%s)"), Path.IsEmpty() ? TEXT("saving off") : *Path);
    SessionBase = Ledger->state().lastTick;
    const bridgespan::State S = Ledger->state();
    UE_LOG(LogTemp, Display, TEXT("BridgeSpan site %016llx: phase %s, generation %u, %d events"), static_cast<unsigned long long>(Found.site.id),
           UTF8_TO_TCHAR(bridgespan::phaseName(S.phase)), S.generation, HistoryLength());
    Publish();
    if (!Request.Cover.IsEmpty())
        SpawnCover(Field, Stream);
}

void ABridgeSpanActor::Publish()
{
    SiteValues = BridgeSpanArt::PackSite(Ledger->site());
    History.Reset();
    for (const bridgespan::Event& E : Ledger->history())
    {
        FBridgeSpanEvent& Out = History.AddDefaulted_GetRef();
        Out.Seq = int64(E.seq), Out.Tick = int64(E.tick), Out.Action = uint8(E.action), Out.Cause = uint8(E.cause), Out.Actor = int64(E.actor);
    }
    if (const AGenerationField* Field = AGenerationField::Find(GetWorld()))
        Place(Field->Definition());
    ServerDigest = Placed;
    ForceNetUpdate();
}

void ABridgeSpanActor::OnRep_Bridge()
{
    // Copied: Unreal's int64 and the standard int64_t may be different 64-bit types.
    std::vector<int64_t> Values;
    for (const int64 V : SiteValues)
        Values.push_back(int64_t(V));
    const std::optional<bridgespan::Site> Site = bridgespan::unpack(Values.data(), Values.size());
    if (!Site)
        return; // Not arrived yet, or not a whole site.
    std::vector<bridgespan::Event> Events;
    for (const FBridgeSpanEvent& E : History)
        Events.push_back({uint64_t(E.Seq), uint64_t(E.Tick), bridgespan::Action(E.Action), bridgespan::Cause(E.Cause), uint32_t(E.Actor)});
    std::string Why;
    std::optional<bridgespan::Ledger> Replayed = bridgespan::Ledger::replay(*Site, Events, &Why);
    if (!Replayed)
    {
        UE_LOG(LogTemp, Error, TEXT("BridgeSpan desync: the replicated history does not replay (%s)"), UTF8_TO_TCHAR(Why.c_str()));
        return;
    }
    Ledger = std::move(Replayed);
    // Tick places the parts once the carved field is here.
}

bridgespan::Verdict ABridgeSpanActor::RequestBuild(const AHorseRunner& Rider)
{
    if (!HasAuthority() || !Ledger)
        return bridgespan::Verdict::NoSite;
    const bridgespan::Site& S = Ledger->site();
    const FVector At = Rider.GetActorLocation();
    if (FVector2D::Distance(FVector2D(At.X, At.Y), FVector2D(bridgespan::detail::cm(S.x), bridgespan::detail::cm(S.y))) > BridgeSpanArt::BuildReach)
        return bridgespan::Verdict::TooFar;
    const APlayerState* Player = Rider.GetPlayerState();
    const uint32 Actor = Player ? uint32(Player->GetPlayerId()) : 0;
    const bridgespan::Verdict Verdict = Ledger->build(NowTick(), Actor);
    UE_LOG(LogTemp, Display, TEXT("BridgeSpan build by %u: %s, phase %s, generation %u"), Actor, UTF8_TO_TCHAR(bridgespan::verdictName(Verdict)),
           UTF8_TO_TCHAR(bridgespan::phaseName(Ledger->state().phase)), Ledger->state().generation);
    if (Verdict == bridgespan::Verdict::Accepted)
    {
        SaveLedger();
        Publish();
    }
    return Verdict;
}

bridgespan::Verdict ABridgeSpanActor::RequestDamage(bridgespan::Cause Cause, uint32 Actor)
{
    if (!HasAuthority() || !Ledger)
        return bridgespan::Verdict::NoSite;
    const bridgespan::Verdict Verdict = Ledger->damage(NowTick(), Cause, Actor);
    UE_LOG(LogTemp, Display, TEXT("BridgeSpan damage (%s): %s, phase %s"), UTF8_TO_TCHAR(bridgespan::causeName(Cause)), UTF8_TO_TCHAR(bridgespan::verdictName(Verdict)),
           UTF8_TO_TCHAR(bridgespan::phaseName(Ledger->state().phase)));
    if (Verdict == bridgespan::Verdict::Accepted)
    {
        SaveLedger();
        Publish();
    }
    return Verdict;
}

FString ABridgeSpanActor::SavePath() const
{
    if (Request.bNoSave)
        return FString();
    if (!Request.File.IsEmpty())
        return Request.File;
    const AGenerationField* Field = AGenerationField::Find(GetWorld());
    return FPaths::ProjectSavedDir() / FString::Printf(TEXT("BridgeSpan-%llu-%016llx.txt"),
        static_cast<unsigned long long>(Field ? Field->Definition().seed : 0), static_cast<unsigned long long>(Ledger->site().id));
}

void ABridgeSpanActor::SaveLedger() const
{
    const FString Path = SavePath();
    const AGenerationField* Field = AGenerationField::Find(GetWorld());
    if (Path.IsEmpty() || !Ledger || !Field)
        return;
    const std::string Text = bridgespan::save(*Ledger, Field->Definition().seed);
    // Written whole to a temporary file, then moved over the old one, so a crash never leaves half a file.
    const FString Temp = Path + TEXT(".tmp");
    if (!FFileHelper::SaveStringToFile(FString(UTF8_TO_TCHAR(Text.c_str())), *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
        !IFileManager::Get().Move(*Path, *Temp, true, true))
    {
        UE_LOG(LogTemp, Error, TEXT("BridgeSpan failed to save to %s"), *Path);
    }
    else
    {
        UE_LOG(LogTemp, Display, TEXT("BridgeSpan saved %d events to %s: phase %s"), HistoryLength(), *Path, UTF8_TO_TCHAR(bridgespan::phaseName(Ledger->state().phase)));
    }
}

void ABridgeSpanActor::Place(const genfield::Field& Field)
{
    const bridgespan::Site& Site = Ledger->site();
    const bridgespan::State State = Ledger->state();
    const std::vector<bridgespan::Part> Physical = bridgespan::physical(Field, Site, State);
    // Collision: one Static, net-addressable box per physical part, named from its id. The ids carry
    // the build generation, so a rebuilt span gets new components and a lost one leaves none.
    TSet<FName> Wanted;
    for (const bridgespan::Part& P : Physical)
    {
        const FName Name = BridgeSpanArt::PartName(P);
        Wanted.Add(Name);
        if (Solids.Contains(Name))
            continue;
        UBoxComponent* Box = NewObject<UBoxComponent>(this, Name);
        // Named and net-addressable before registering, so the server and every client refer to the
        // same component when a horse stands on it.
        Box->SetNetAddressable();
        Box->SetMobility(EComponentMobility::Static);
        Box->SetupAttachment(GetRootComponent());
        Box->SetRelativeTransform(BridgeSpanArt::ToTransform(P.box));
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

    // The look: one instanced batch per tint, rebuilt from the current state. Not on a dedicated server.
    for (int32& N : LookCounts)
        N = 0;
    if (GetNetMode() != NM_DedicatedServer)
    {
        if (Looks.IsEmpty())
        {
            UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
            UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"),
                                                                      nullptr, LOAD_NoWarn | LOAD_Quiet);
            for (uint8 Tint = 0; Tint < bridgespan::TintCount; ++Tint)
            {
                auto* Batch = NewObject<UInstancedStaticMeshComponent>(this, FName(*FString::Printf(TEXT("BridgeSpanLook_%d"), Tint)));
                Batch->SetupAttachment(GetRootComponent());
                Batch->SetStaticMesh(Cube);
                Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Batch->SetCanEverAffectNavigation(false);
                if (Base)
                {
                    UMaterialInstanceDynamic* Paint = UMaterialInstanceDynamic::Create(Base, this);
                    Paint->SetVectorParameterValue(TEXT("Color"), BridgeSpanArt::TintColour(Tint));
                    Batch->SetMaterial(0, Paint);
                }
                Batch->RegisterComponent();
                Looks.Add(Batch);
            }
        }
        TArray<TArray<FTransform>> ByTint;
        ByTint.SetNum(Looks.Num());
        for (const bridgespan::Part& P : bridgespan::cosmetic(Field, Site, State, Look))
        {
            ++LookCounts[size_t(P.kind)];
            if (P.tint < ByTint.Num())
            {
                // The engine cube is 100 cm and centred.
                FTransform T = BridgeSpanArt::ToTransform(P.box);
                T.SetScale3D(FVector(P.box.hx, P.box.hy, P.box.hz) / 50.0);
                ByTint[P.tint].Add(T);
            }
        }
        for (int32 Tint = 0; Tint < Looks.Num(); ++Tint)
        {
            Looks[Tint]->ClearInstances();
            Looks[Tint]->AddInstances(ByTint[Tint], false, true);
        }
    }
    else
    {
        for (const bridgespan::Part& P : bridgespan::cosmetic(Field, Site, State, Look))
            ++LookCounts[size_t(P.kind)];
    }

    PlacedLedger = Ledger->digest();
    PlacedField = 0;
    if (const AGenerationField* Built = AGenerationField::Find(GetWorld()))
        PlacedField = Built->Checksum();
    Placed = genfield::mix(PlacedLedger ^ bridgespan::digest(Physical));
    bPlaced = true;
    UE_LOG(LogTemp, Display, TEXT("BridgeSpan placed on %s: phase %s, generation %u, %d solids, %d bays, %d posts, %d debris, digest %016llx"),
           HasAuthority() ? TEXT("server") : TEXT("client"), UTF8_TO_TCHAR(bridgespan::phaseName(State.phase)), State.generation, Solids.Num(),
           CountSolids(bridgespan::Kind::Deck), LookCounts[size_t(bridgespan::Kind::Post)], LookCounts[size_t(bridgespan::Kind::Debris)],
           static_cast<unsigned long long>(Placed));
}

void ABridgeSpanActor::SpawnCover(const AGenerationField& Field, const stream::Ground& Stream)
{
    if (ABiomeRecipes::Find(GetWorld()))
    {
        UE_LOG(LogTemp, Error, TEXT("BridgeSpan: a BiomeRecipes actor already exists; use -BridgeSpanCover instead of BiomeRecipes"));
        return;
    }
    const uint8 Preset = BiomeRecipesArt::PresetIndex(Request.Cover);
    if (Preset == BiomeRecipesArt::NoPreset)
    {
        UE_LOG(LogTemp, Error, TEXT("BridgeSpan: unknown cover preset '%s'"), *Request.Cover);
        return;
    }
    // The stream's clearances and the bridge's reserved footprint, so no tree grows through the
    // deck or onto its approaches, built or not.
    std::vector<biome::Override> Clear = stream::overrides(Stream);
    for (biome::Override& O : bridgespan::overrides(Field.Definition(), Ledger->site(), Design))
        Clear.push_back(std::move(O));
    FActorSpawnParameters Params;
    Params.bDeferConstruction = true;
    auto* Biome = GetWorld()->SpawnActor<ABiomeRecipes>(ABiomeRecipes::StaticClass(), FTransform::Identity, Params);
    if (!Biome)
        return;
    BiomeRecipesArt::FDefinition Definition;
    Definition.From = Preset;
    Definition.To = BiomeRecipesArt::NoPreset;
    Definition.bVista = false;
    Biome->Configure(Definition);
    Biome->ConfigureOverrides(Clear);
    Biome->FinishSpawning(FTransform::Identity);
    UE_LOG(LogTemp, Display, TEXT("BridgeSpan: planted %s with %d clearances"), *Request.Cover, int32(Clear.size()));
}

// ---------------------------------------------------------------------------------------------

UBridgeSpanAction::UBridgeSpanAction()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickInterval = 0.f; // F is read with WasInputKeyJustPressed, which is only true on one frame.
}

void UBridgeSpanAction::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    if (!Horse || !Horse->IsLocallyControlled())
        return;
    const ABridgeSpanActor* Bridge = ABridgeSpanActor::Find(GetWorld());
    const bridgespan::Site* Site = Bridge ? Bridge->GetSite() : nullptr;
    Prompt.Reset();
    if (!Site)
        return;
    const FVector At = Horse->GetActorLocation();
    const double Distance = FVector2D::Distance(FVector2D(At.X, At.Y), FVector2D(bridgespan::detail::cm(Site->x), bridgespan::detail::cm(Site->y)));
    if (Distance > BridgeSpanArt::PromptReach)
        return;
    Prompt = BridgeSpanArt::PromptFor(Bridge->GetState().phase);
    if (Prompt.IsEmpty())
        return;
    // One line that replaces itself, so the prompt never stacks.
    static const uint64 PromptKey = genfield::mix(bridgespan::kLayer);
    if (GEngine)
        GEngine->AddOnScreenDebugMessage(PromptKey, 0.2f, FColor(255, 214, 140), Prompt);
    if (const auto* PC = Cast<APlayerController>(Horse->GetController()); PC && PC->WasInputKeyJustPressed(EKeys::F))
        ServerBuild();
}

void UBridgeSpanAction::ServerBuild_Implementation()
{
    ABridgeSpanActor* Bridge = ABridgeSpanActor::Find(GetWorld());
    const auto* Horse = Cast<AHorseRunner>(GetOwner());
    const bridgespan::Verdict Verdict = Bridge && Horse ? Bridge->RequestBuild(*Horse) : bridgespan::Verdict::NoSite;
    ClientResult(uint8(Verdict), uint8(Bridge ? Bridge->GetState().phase : bridgespan::Phase::Unbuilt));
}

void UBridgeSpanAction::ServerTestDamage_Implementation()
{
    ABridgeSpanActor* Bridge = ABridgeSpanActor::Find(GetWorld());
    const auto* Horse = Cast<AHorseRunner>(GetOwner());
    if (!Bridge || !Horse || !Bridge->AllowsTestEvents())
    {
        UE_LOG(LogTemp, Warning, TEXT("BridgeSpan: test damage refused; the server needs -BridgeSpanTestEvents"));
        ClientResult(uint8(bridgespan::Verdict::Malformed), uint8(Bridge ? Bridge->GetState().phase : bridgespan::Phase::Unbuilt));
        return;
    }
    const APlayerState* Player = Horse->GetPlayerState();
    const bridgespan::Verdict Verdict = Bridge->RequestDamage(bridgespan::Cause::Test, Player ? uint32(Player->GetPlayerId()) : 0);
    ClientResult(uint8(Verdict), uint8(Bridge->GetState().phase));
}

void UBridgeSpanAction::ClientResult_Implementation(uint8 Verdict, uint8 Phase)
{
    Results.Add(Verdict);
    if (GEngine)
        GEngine->AddOnScreenDebugMessage(-1, 3, FColor(255, 214, 140),
                                         BridgeSpanArt::ResultText(bridgespan::Verdict(Verdict), bridgespan::Phase(Phase)));
}

// ---------------------------------------------------------------------------------------------

void UBridgeSpanFeature::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    if (!Collection.InitializeDependency<UStreamFordFeature>())
        UE_LOG(LogTemp, Warning, TEXT("BridgeSpan needs -PastureFeatures=GenerationField,StreamFord as well"));
}

void UBridgeSpanFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_Client)
        return;
    FActorSpawnParameters Params;
    Params.bDeferConstruction = true;
    auto* Bridge = World.SpawnActor<ABridgeSpanActor>(ABridgeSpanActor::StaticClass(), FTransform::Identity, Params);
    if (!Bridge)
        return;
    Bridge->Configure(BridgeSpanArt::FromCommandLine(FCommandLine::Get()));
    Bridge->FinishSpawning(FTransform::Identity);
}

void UBridgeSpanFeature::HorseReady(AHorseRunner& Horse)
{
    AddReplicatedComponent<UBridgeSpanAction>(Horse);
}
