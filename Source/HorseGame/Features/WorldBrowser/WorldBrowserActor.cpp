#include "Features/WorldBrowser/WorldBrowserActor.h"

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/GlobeEntry/GlobeEntryActor.h"
#include "Features/RideNaqeeb/RidingFeel.h"
#include "Features/TrailMenu/TrailMenu.h"
#include "Features/WorldBrowser/WorldBrowserWidgets.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "TimerManager.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogWorldBrowser, Log, All);

namespace
{
const TCHAR* const WorldBrowserSection = TEXT("WorldBrowser");
const TCHAR* const WorldBrowserMenuLabel = TEXT("WORLD BROWSER");
constexpr int32 WorldBrowserSaveEvery = 30; // Steps between save points.
constexpr double WorldBrowserCaptionLife = 6;
} // namespace

// ---------------------------------------------------------------------------------------------
// Settings and options.

WorldBrowserArt::FServerConfig WorldBrowserArt::FromCommandLine(const TCHAR* CommandLine)
{
    FServerConfig Out;
    // The same parse (and clamps) as GlobeEntry, so the browser always describes the ground riders
    // stand on.
    const globeentry::Settings Globe = GlobeEntryArt::FromCommandLine(CommandLine).Settings;
    Out.Settings = {Globe.seed, Globe.depth, Globe.step};
    double Ms = 0;
    if (FParse::Value(CommandLine, TEXT("WorldBrowserFrameMs="), Ms) && Ms > 0)
        Out.FrameMs = FMath::Min(Ms, 50.0);
    if (FParse::Value(CommandLine, TEXT("WorldBrowserBudgetMs="), Ms) && Ms > 0)
        Out.BudgetMs = Ms;
    Out.bPersist = FParse::Param(CommandLine, TEXT("WorldBrowserPersist"));
    FString Name = TEXT("World");
    FParse::Value(CommandLine, TEXT("WorldBrowserSave="), Name);
    // A plain file name inside Saved/WorldBrowser: letters, digits, '-' and '_' only.
    Name = Name.Left(64);
    for (TCHAR& C : Name)
        if (!FChar::IsAlnum(C) && C != '-' && C != '_')
            C = '_';
    Out.SavePath = FPaths::ProjectSavedDir() / TEXT("WorldBrowser") / (Name.IsEmpty() ? FString(TEXT("World")) : Name) + TEXT(".txt");
    return Out;
}

worldbrowser::Options WorldBrowserArt::LoadOptions()
{
    worldbrowser::Options O;
    if (!GConfig)
        return O;
    GConfig->GetBool(WorldBrowserSection, TEXT("Captions"), O.captions, GGameUserSettingsIni);
    GConfig->GetBool(WorldBrowserSection, TEXT("HighContrast"), O.highContrast, GGameUserSettingsIni);
    GConfig->GetBool(WorldBrowserSection, TEXT("ShapeSigns"), O.shapeSigns, GGameUserSettingsIni);
    GConfig->GetInt(WorldBrowserSection, TEXT("Foliage"), O.foliage, GGameUserSettingsIni);
    O.foliage = FMath::Clamp(O.foliage, 0, 2);
    O.reducedMotion = Riding::ReducedMotion();
    return O;
}

void WorldBrowserArt::SaveOptions(const worldbrowser::Options& O, bool bWriteMotion)
{
    if (!GConfig)
        return;
    GConfig->SetBool(WorldBrowserSection, TEXT("Captions"), O.captions, GGameUserSettingsIni);
    GConfig->SetBool(WorldBrowserSection, TEXT("HighContrast"), O.highContrast, GGameUserSettingsIni);
    GConfig->SetBool(WorldBrowserSection, TEXT("ShapeSigns"), O.shapeSigns, GGameUserSettingsIni);
    GConfig->SetInt(WorldBrowserSection, TEXT("Foliage"), O.foliage, GGameUserSettingsIni);
    // Shared with the TrailMenu's REDUCED MOTION: written only when the browser's row toggled it.
    if (bWriteMotion)
        GConfig->SetBool(TEXT("Riding"), TEXT("ReducedMotion"), O.reducedMotion, GGameUserSettingsIni);
    GConfig->Flush(false, GGameUserSettingsIni);
}

void WorldBrowserArt::ApplyFoliage(int32 Foliage)
{
    const float Scale = float(worldbrowser::foliageScale(Foliage));
    for (const TCHAR* Name : {TEXT("foliage.DensityScale"), TEXT("grass.DensityScale")})
        if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name))
            Var->Set(Scale, ECVF_SetByGameSetting);
}

// ---------------------------------------------------------------------------------------------
// The shared generation.

AWorldBrowserState::AWorldBrowserState()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    SetReplicatingMovement(false);
    PrimaryActorTick.bCanEverTick = true;
    SetNetUpdateFrequency(4);
}

void AWorldBrowserState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AWorldBrowserState, Seed);
    DOREPLIFETIME(AWorldBrowserState, Depth);
    DOREPLIFETIME(AWorldBrowserState, Target);
    DOREPLIFETIME(AWorldBrowserState, Generation);
    DOREPLIFETIME(AWorldBrowserState, CompletedStep);
    DOREPLIFETIME(AWorldBrowserState, bPaused);
    DOREPLIFETIME(AWorldBrowserState, bBudgetStop);
    DOREPLIFETIME(AWorldBrowserState, bGroundDepends);
    DOREPLIFETIME(AWorldBrowserState, DigestStep);
    DOREPLIFETIME(AWorldBrowserState, Digest);
    DOREPLIFETIME(AWorldBrowserState, Status);
    DOREPLIFETIME(AWorldBrowserState, SaveStatus);
}

AWorldBrowserState* AWorldBrowserState::Find(const UWorld* World)
{
    if (!World)
        return nullptr;
    TActorIterator<AWorldBrowserState> It(const_cast<UWorld*>(World));
    return It ? *It : nullptr;
}

worldbrowser::Settings AWorldBrowserState::GetSettings() const
{
    return {uint32(Seed), Depth, Target};
}

void AWorldBrowserState::Configure(const WorldBrowserArt::FServerConfig& InConfig, bool bGroundDependsOnWorld)
{
    Config = InConfig;
    Seed = int32(Config.Settings.seed);
    Depth = Config.Settings.depth;
    Target = Config.Settings.target;
    bGroundDepends = bGroundDependsOnWorld;
}

void AWorldBrowserState::BeginPlay()
{
    Super::BeginPlay();
    if (HasAuthority())
        StartServer();
}

void AWorldBrowserState::StartServer()
{
    const worldbrowser::Settings Settings = GetSettings();
    Session = MakeUnique<worldbrowser::Session>(Settings);
    SessionGeneration = Generation;
    bVerified = true;
    SaveStatus = Config.bPersist ? TEXT("NO SAVE YET. A NEW WORLD") : TEXT("NOT SAVED. START THE SERVER WITH -WORLDBROWSERPERSIST TO KEEP IT");
    if (Config.bPersist)
    {
        FString Text;
        if (FFileHelper::LoadFileToString(Text, *Config.SavePath))
        {
            const worldbrowser::Saved Saved = worldbrowser::readSave(TCHAR_TO_UTF8(*Text), Settings);
            if (Saved.ok())
            {
                Session->resume(Saved);
                LastSavedStep = Saved.step; // Already on disk: the next save point is 30 steps on.
                SaveStatus = FString::Printf(TEXT("RESUMING THE SAVE AT STEP %d"), Saved.step);
            }
            else if (Saved.present)
            {
                // Keep the refused save beside the new one rather than overwrite it.
                IFileManager::Get().Move(*(Config.SavePath + TEXT(".refused")), *Config.SavePath, true);
                SaveStatus = FString::Printf(TEXT("SAVE REFUSED: %s. STARTING A NEW WORLD"), UTF8_TO_TCHAR(Saved.refused.c_str()));
            }
        }
    }
    UE_LOG(LogWorldBrowser, Display, TEXT("WorldBrowser server: seed %d depth %d target %d, %s"), Seed, Depth, Target, *SaveStatus);
    // A target of step 0 is complete before the first tick: publish it now so clients can verify.
    if (Session->done() && !Session->resuming())
        Publish();
    RefreshStatus();
}

void AWorldBrowserState::EndPlay(const EEndPlayReason::Type Reason)
{
    if (HasAuthority() && Session && Session->error().empty() && !Session->resuming())
        Save();
    Super::EndPlay(Reason);
}

void AWorldBrowserState::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (HasAuthority())
        TickServer();
    else
        TickClient();
}

void AWorldBrowserState::TickServer()
{
    if (!Session || Session->done() || Session->paused() || bBudgetStop)
        return;
    const bool bWasResuming = Session->resuming();
    const double Start = FPlatformTime::Seconds();
    auto Elapsed = [Start] { return (FPlatformTime::Seconds() - Start) * 1000.0; };
    // While resuming, replay up to the saved step only, so the replay never counts as new work.
    const int32 Cap = bWasResuming ? Session->resumeStep() - Session->step() : TNumericLimits<int32>::Max();
    Session->advance(Cap, Elapsed, Config.FrameMs);
    if (!Session->error().empty())
    {
        const FString Why = UTF8_TO_TCHAR(Session->error().c_str());
        UE_LOG(LogWorldBrowser, Warning, TEXT("WorldBrowser save refused: %s"), *Why);
        IFileManager::Get().Move(*(Config.SavePath + TEXT(".refused")), *Config.SavePath, true);
        SaveStatus = FString::Printf(TEXT("SAVE REFUSED: %s. STARTING A NEW WORLD"), *Why);
        Session = MakeUnique<worldbrowser::Session>(GetSettings());
        ++Generation;
        SessionGeneration = Generation;
        CompletedStep = 0;
        DigestStep = -1;
        RefreshStatus();
        return;
    }
    const bool bJustResumed = bWasResuming && !Session->resuming();
    if (!bWasResuming && Config.BudgetMs > 0)
    {
        BudgetSpent += Elapsed();
        if (BudgetSpent >= Config.BudgetMs && !Session->done())
        {
            bBudgetStop = true;
            UE_LOG(LogWorldBrowser, Display, TEXT("WorldBrowser budget stop at step %d after %.0f ms"), Session->step(), BudgetSpent);
        }
    }
    CompletedStep = Session->step();
    if (Session->done() || bBudgetStop || bJustResumed ||
        (!Session->resuming() && CompletedStep - FMath::Max(LastSavedStep, 0) >= WorldBrowserSaveEvery))
        Publish();
    if (bJustResumed)
    {
        SaveStatus = FString::Printf(TEXT("RESUMED THE SAVE AT STEP %d"), Session->step());
        UE_LOG(LogWorldBrowser, Display, TEXT("WorldBrowser resumed the save at step %d"), Session->step());
    }
    RefreshStatus();
}

void AWorldBrowserState::Publish()
{
    if (!Session || Session->resuming())
        return;
    DigestStep = Session->step();
    Digest = Session->digest();
    CheckedStep = DigestStep; // The server's world is the reference.
    Save();
    LastSavedStep = DigestStep;
    if (Session->done())
        UE_LOG(LogWorldBrowser, Display, TEXT("WorldBrowser generation complete at step %d, digest %016llx"), DigestStep, Digest);
    ForceNetUpdate();
}

void AWorldBrowserState::Save()
{
    if (!Config.bPersist || !Session)
        return;
    const FString Temp = Config.SavePath + TEXT(".tmp");
    const FString Text = UTF8_TO_TCHAR(worldbrowser::saveText(*Session).c_str());
    if (FFileHelper::SaveStringToFile(Text, *Temp) && IFileManager::Get().Move(*Config.SavePath, *Temp, true))
        SaveStatus = FString::Printf(TEXT("SAVED AT STEP %d"), Session->step());
    else
    {
        SaveStatus = TEXT("COULD NOT WRITE THE SAVE");
        UE_LOG(LogWorldBrowser, Error, TEXT("WorldBrowser could not save %s"), *Config.SavePath);
    }
}

void AWorldBrowserState::RefreshStatus()
{
    if (!Session)
        return;
    if (Session->resuming())
        Status = FString::Printf(TEXT("RESUMING: REPLAYING TO STEP %d"), Session->resumeStep());
    else if (Session->done())
        Status = TEXT("COMPLETE");
    else if (bBudgetStop)
        Status = FString::Printf(TEXT("BUDGET STOP AT STEP %d. RESTART THE SERVER TO RESUME"), Session->step());
    else if (Session->paused())
        Status = TEXT("PAUSED BY THE HOST");
    else
        Status = TEXT("GENERATING");
}

FString AWorldBrowserState::HandleRequest(bool bFromHost, worldbrowser::Request Request, const worldbrowser::Settings& Proposed)
{
    check(HasAuthority());
    const std::string Why = worldbrowser::authorize(bFromHost, Request, bGroundDepends, &Proposed);
    if (!Why.empty() || !Session)
        return Why.empty() ? FString(TEXT("THE WORLD IS NOT READY")) : FString(UTF8_TO_TCHAR(Why.c_str()));
    switch (Request)
    {
    case worldbrowser::Request::Pause:
    case worldbrowser::Request::Resume:
        Session->pause(Request == worldbrowser::Request::Pause);
        bPaused = Session->paused();
        if (bPaused)
            Publish();
        break;
    case worldbrowser::Request::NewWorld:
        Config.Settings = Proposed;
        Seed = int32(Proposed.seed);
        Depth = Proposed.depth;
        Target = Proposed.target;
        ++Generation;
        Session = MakeUnique<worldbrowser::Session>(Proposed);
        SessionGeneration = Generation;
        bPaused = bBudgetStop = false;
        BudgetSpent = 0;
        CompletedStep = 0;
        DigestStep = -1;
        LastSavedStep = -1;
        SaveStatus = Config.bPersist ? TEXT("A NEW WORLD. SAVED AS IT GROWS") : TEXT("A NEW WORLD. NOT SAVED");
        break;
    }
    RefreshStatus();
    ForceNetUpdate();
    UE_LOG(LogWorldBrowser, Display, TEXT("WorldBrowser request %d accepted: %s"), int32(Request), *Status);
    return FString();
}

void AWorldBrowserState::TickClient()
{
    if (Depth < 1 || Depth > 5)
        return;
    if (!Session || SessionGeneration != Generation || Session->settings() != GetSettings())
    {
        Session = MakeUnique<worldbrowser::Session>(GetSettings());
        SessionGeneration = Generation;
        bVerified = bDesynced = false;
        CheckedStep = -1;
    }
    if (Session->step() < CompletedStep)
    {
        // Stop at the next published digest so it can be compared.
        const int32 Until = DigestStep > Session->step() ? FMath::Min(DigestStep, CompletedStep) : CompletedStep;
        const double Start = FPlatformTime::Seconds();
        Session->advance(Until - Session->step(), [Start] { return (FPlatformTime::Seconds() - Start) * 1000.0; }, 1.5);
    }
    if (DigestStep >= 0 && Session->step() == DigestStep && CheckedStep != DigestStep)
    {
        CheckedStep = DigestStep;
        bVerified = Session->digest() == Digest;
        if (!bVerified && !bDesynced)
            UE_LOG(LogWorldBrowser, Warning, TEXT("WorldBrowser desync at step %d: local %016llx, server %016llx"), DigestStep,
                   Session->digest(), Digest);
        bDesynced |= !bVerified;
        if (bVerified && DigestStep == Target)
            UE_LOG(LogWorldBrowser, Display, TEXT("WorldBrowser client matches the server at step %d"), DigestStep);
    }
}

// ---------------------------------------------------------------------------------------------
// Requests.

UWorldBrowserRider::UWorldBrowserRider()
{
    SetIsReplicatedByDefault(true);
}

void UWorldBrowserRider::ServerRequest_Implementation(uint8 Kind, int32 NewSeed, int32 NewDepth, int32 NewTarget)
{
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    AWorldBrowserState* State = AWorldBrowserState::Find(GetWorld());
    if (!Horse || !State || Kind > uint8(worldbrowser::Request::NewWorld))
    {
        ClientReply(Kind, false, TEXT("THE WORLD IS NOT READY"));
        return;
    }
    // The host is the listen server's own rider. A dedicated server has no host: its settings come
    // from its command line only.
    const ENetMode Mode = GetWorld()->GetNetMode();
    const bool bHost = (Mode == NM_ListenServer || Mode == NM_Standalone) && Horse->IsLocallyControlled();
    const FString Why = State->HandleRequest(bHost, worldbrowser::Request(Kind), {uint32(NewSeed), NewDepth, NewTarget});
    UE_LOG(LogWorldBrowser, Display, TEXT("WorldBrowser request %d from %s: %s"), int32(Kind), *Horse->GetName(),
           Why.IsEmpty() ? TEXT("accepted") : *Why);
    ClientReply(Kind, Why.IsEmpty(), Why);
}

void UWorldBrowserRider::ClientReply_Implementation(uint8 Kind, bool bAccepted, const FString& Reason)
{
    ++Replies;
    Accepted += bAccepted ? 1 : 0;
    LastReason = Reason;
    UE_LOG(LogWorldBrowser, Display, TEXT("WorldBrowser reply to request %d: %s"), int32(Kind), bAccepted ? TEXT("accepted") : *Reason);
}

// ---------------------------------------------------------------------------------------------
// The feature.

UWorldBrowserFeature::UWorldBrowserFeature()
{
    bEnabledByDefault = false;
}

void UWorldBrowserFeature::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    Options = WorldBrowserArt::LoadOptions();
}

void UWorldBrowserFeature::Deinitialize()
{
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(AttachTimer);
        World->GetTimerManager().ClearTimer(CaptionTimer);
        if (auto* Menu = World->GetSubsystem<UTrailMenuFeature>())
            Menu->RemoveSessionEntry(WorldBrowserMenuLabel);
        if (UGameViewportClient* Viewport = World->GetGameViewport())
        {
            if (Widget)
                Viewport->RemoveViewportWidgetContent(Widget.ToSharedRef());
            if (Hud)
                Viewport->RemoveViewportWidgetContent(Hud.ToSharedRef());
        }
    }
    Widget.Reset();
    Hud.Reset();
    Super::Deinitialize();
}

void UWorldBrowserFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.WorldType != EWorldType::Game && World.WorldType != EWorldType::PIE)
        return;
    if (World.GetNetMode() != NM_Client)
    {
        FActorSpawnParameters Params;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        Params.bDeferConstruction = true;
        if (auto* State = World.SpawnActor<AWorldBrowserState>(Params))
        {
            // Riders standing on GlobeEntry or PlanetGround ground depend on this world's settings.
            const bool bGround = World.GetSubsystem<UGlobeEntryFeature>() != nullptr;
            State->Configure(WorldBrowserArt::FromCommandLine(FCommandLine::Get()), bGround);
            State->FinishSpawning(FTransform::Identity);
        }
    }
    if (World.GetNetMode() == NM_DedicatedServer)
        return;
    WorldBrowserArt::ApplyFoliage(Options.foliage);
    World.GetTimerManager().SetTimer(AttachTimer, this, &UWorldBrowserFeature::Attach, 0.25f, true);
    World.GetTimerManager().SetTimer(CaptionTimer, this, &UWorldBrowserFeature::UpdateCaptions, 0.5f, true);
#if !UE_BUILD_SHIPPING
    if (FParse::Param(FCommandLine::Get(), TEXT("WorldBrowserReview")) && FApp::CanEverRender())
        World.GetTimerManager().SetTimer(ReviewTimer, this, &UWorldBrowserFeature::RunReview, 0.25f, true);
#endif
}

void UWorldBrowserFeature::HorseReady(AHorseRunner& Horse)
{
    AddReplicatedComponent<UWorldBrowserRider>(Horse);
}

void UWorldBrowserFeature::RunReview()
{
    // Each stage sets up one page, waits for it to settle on screen, then captures it.
    const double Now = FPlatformTime::Seconds();
    if (Now < ReviewWait)
        return;
    const AWorldBrowserState* State = AWorldBrowserState::Find(GetWorld());
    const worldbrowser::Session* Session = LocalSession();
    int32 Cell = -1;
    double Bearing = 0;
    bool bOnPlanet = false;
    if (ReviewStage == 0 && (!State || !Session || !State->IsVerified() || Session->step() < Session->settings().target ||
                             !LocateRider(Cell, Bearing, bOnPlanet) || !bOnPlanet || !Hud))
        return;
    auto Shot = [&](const TCHAR* Name) {
        FScreenshotRequest::RequestScreenshot(FString(TEXT("WorldBrowser-")) + Name, true, false);
        UE_LOG(LogWorldBrowser, Display, TEXT("WorldBrowser review: captured %s"), Name);
    };
    // Even stages set a page up; odd stages capture it a moment later, once it has been drawn.
    worldbrowser::Options O = Options;
    static const TCHAR* const Names[] = {TEXT("Globe"), TEXT("Regional"), TEXT("TrailInspect"), TEXT("HighContrast"), TEXT("CaptionsHighContrast"),
                                         TEXT("Captions")};
    const int32 Stage = ReviewStage++;
    if (Stage % 2 == 1)
    {
        if (Stage / 2 < int32(UE_ARRAY_COUNT(Names)))
            Shot(Names[Stage / 2]);
        ReviewWait = Now + 0.5;
        return;
    }
    switch (Stage / 2)
    {
    case 0:
        O = {};
        SetOptions(O, false);
        OpenBrowser();
        SelectReach(Browser.view().riderCell);
        SetLayer(TEXT("biome"));
        break;
    case 1: ZoomIn(); SetLayer(TEXT("drainage")); break;
    case 2: ZoomIn(); SetLayer(TEXT("sky")); SetInspecting(true); break;
    case 3: O.highContrast = true; SetOptions(O, false); ZoomOut(); SetLayer(TEXT("temperature")); break;
    case 4: CloseBrowser(); O.captions = true; SetOptions(O, false); break;
    case 5: O.highContrast = false; SetOptions(O, false); break;
    default:
        GetWorld()->GetTimerManager().ClearTimer(ReviewTimer);
        UE_LOG(LogWorldBrowser, Display, TEXT("WorldBrowser review: done"));
        return;
    }
    ReviewWait = Now + 1.5;
}

void UWorldBrowserFeature::Attach()
{
    UWorld* World = GetWorld();
    if (!World)
        return;
    if (auto* Menu = World->GetSubsystem<UTrailMenuFeature>())
        Menu->AddSessionEntry(WorldBrowserMenuLabel, [Weak = TWeakObjectPtr<UWorldBrowserFeature>(this)] {
            if (Weak.IsValid())
                Weak->OpenBrowser();
        });
    if (FApp::CanEverRender() && !Hud)
    {
        if (!World->GetGameViewport())
            return; // Try again on the next tick.
        Hud = WorldBrowserWidgets::MakeHud(this);
        World->GetGameViewport()->AddViewportWidgetContent(Hud.ToSharedRef(), 40);
    }
    World->GetTimerManager().ClearTimer(AttachTimer);
}

const worldbrowser::Session* UWorldBrowserFeature::LocalSession() const
{
    const AWorldBrowserState* State = AWorldBrowserState::Find(GetWorld());
    return State ? State->LocalSession() : nullptr;
}

bool UWorldBrowserFeature::LocateRider(int32& Cell, double& Bearing, bool& bOnPlanet) const
{
    const worldbrowser::Session* Session = LocalSession();
    APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
    if (!Session || !PC || !PC->IsLocalController() || !PC->GetPawn())
        return false;
    const planet::World& W = Session->world();
    const FVector At = PC->GetPawn()->GetActorLocation();
    const double Yaw = FMath::DegreesToRadians(PC->GetControlRotation().Yaw);
    const UGlobeEntryFeature* Globe = GetWorld()->GetSubsystem<UGlobeEntryFeature>();
    const auto SameWorld = [&](const globeentry::Settings& G) {
        return G.seed == Session->settings().seed && G.depth == Session->settings().depth && G.step == Session->settings().target;
    };
    if (Globe && Globe->IsReady() && SameWorld(Globe->GetRegion().settings))
    {
        const globeentry::Region& Region = Globe->GetRegion();
        const double R = globeentry::cmPerRadian(Region.settings);
        const planet::V P = globeentry::direction(Region.basis, R, At.X, At.Y);
        const planet::V Ahead = globeentry::direction(Region.basis, R, At.X + 100 * FMath::Cos(Yaw), At.Y + 100 * FMath::Sin(Yaw));
        Cell = W.grid.nearest(P);
        Bearing = worldbrowser::bearingOf(P, Ahead - P);
        bOnPlanet = true;
        return true;
    }
    // Not on the planet: show the first place to ride, facing the camera's yaw.
    const planetground::Snapshot Snap{Session->shared(), Session->settings().seed, planetground::kSimulationVersion, Session->step()};
    const planetground::Anchor A = planetground::temperate(Snap);
    Cell = W.grid.nearest(planet::cube(A.face, A.u, A.v));
    Bearing = FMath::Fmod(PC->GetControlRotation().Yaw + 360.0, 360.0);
    bOnPlanet = false;
    return true;
}

bool UWorldBrowserFeature::OpenBrowser()
{
    APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
    int32 Cell = -1;
    double Bearing = 0;
    bool bOnPlanet = false;
    if (!PC || Browser.open() || !LocateRider(Cell, Bearing, bOnPlanet))
        return false;
    // The TrailMenu may have changed REDUCED MOTION since; follow it unless a probe set options in memory.
    if (!bOptionsInMemory)
        Options.reducedMotion = Riding::ReducedMotion();
    OpenedRotation = PC->GetControlRotation();
    Browser.openAt(Cell, Bearing, OpenedRotation.Yaw);
    Zoom = {};
    Zoom.retarget(FPlatformTime::Seconds(), worldbrowser::zoomOf(worldbrowser::Scale::Globe), 0);
    Rejection.Empty();
    ShowWidget(true);
    UE_LOG(LogWorldBrowser, Display, TEXT("WorldBrowser open at cell %d, bearing %.1f, %s"), Cell, Bearing,
           bOnPlanet ? TEXT("on the planet") : TEXT("rider in the arena"));
    return true;
}

void UWorldBrowserFeature::CloseBrowser()
{
    if (!Browser.open())
        return;
    const double Yaw = Browser.close();
    ShowWidget(false);
    if (APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr)
    {
        FRotator Back = OpenedRotation;
        Back.Yaw = Yaw;
        PC->SetControlRotation(Back);
    }
}

void UWorldBrowserFeature::ShowWidget(bool bShow)
{
    UWorld* World = GetWorld();
    UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
    APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
    if (!FApp::CanEverRender() || !Viewport || !PC)
        return;
    if (bShow && !Widget)
    {
        Widget = WorldBrowserWidgets::MakeBrowser(this);
        Viewport->AddViewportWidgetContent(Widget.ToSharedRef(), 100);
        PC->FlushPressedKeys();
        PC->SetShowMouseCursor(true);
        PC->SetInputMode(FInputModeUIOnly().SetWidgetToFocus(Widget).SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock));
    }
    else if (!bShow && Widget)
    {
        Viewport->RemoveViewportWidgetContent(Widget.ToSharedRef());
        Widget.Reset();
        PC->FlushPressedKeys();
        PC->SetShowMouseCursor(false);
        PC->SetInputMode(FInputModeGameOnly());
    }
}

void UWorldBrowserFeature::ZoomIn()
{
    Browser.zoomIn();
    Zoom.retarget(FPlatformTime::Seconds(), worldbrowser::zoomOf(Browser.view().scale), worldbrowser::transitionSeconds(Options));
}

void UWorldBrowserFeature::ZoomOut()
{
    Browser.zoomOut();
    Zoom.retarget(FPlatformTime::Seconds(), worldbrowser::zoomOf(Browser.view().scale), worldbrowser::transitionSeconds(Options));
}

TArray<const worldbrowser::LayerProvider*> UWorldBrowserFeature::VisibleLayers() const
{
    TArray<const worldbrowser::LayerProvider*> Out;
    for (const worldbrowser::LayerProvider* P : Layers.visible(bInspect))
        Out.Add(P);
    return Out;
}

const worldbrowser::LayerProvider* UWorldBrowserFeature::CurrentLayer() const
{
    const TArray<const worldbrowser::LayerProvider*> Visible = VisibleLayers();
    for (const auto* P : Visible)
        if (LayerId == UTF8_TO_TCHAR(P->id().c_str()))
            return P;
    return Visible.Num() ? Visible[0] : nullptr;
}

bool UWorldBrowserFeature::SetLayer(const FString& Id)
{
    for (const auto* P : VisibleLayers())
        if (Id == UTF8_TO_TCHAR(P->id().c_str()))
        {
            LayerId = Id;
            return true;
        }
    return false;
}

void UWorldBrowserFeature::CycleLayer(int32 Delta)
{
    const TArray<const worldbrowser::LayerProvider*> Visible = VisibleLayers();
    if (Visible.IsEmpty())
        return;
    const int32 Index = Visible.IndexOfByKey(CurrentLayer());
    LayerId = UTF8_TO_TCHAR(Visible[(FMath::Max(Index, 0) + Delta + Visible.Num()) % Visible.Num()]->id().c_str());
}

void UWorldBrowserFeature::SetInspecting(bool bOn)
{
    bInspect = bOn;
    // Leaving inspection falls back from a technical layer to the first visible one.
    if (!bInspect && CurrentLayer() && UTF8_TO_TCHAR(CurrentLayer()->id().c_str()) != LayerId)
        LayerId = UTF8_TO_TCHAR(CurrentLayer()->id().c_str());
}

FString UWorldBrowserFeature::SelectReach(int32 Cell)
{
    const worldbrowser::Session* Session = LocalSession();
    if (!Session)
        return Rejection = TEXT("THE WORLD IS NOT READY");
    std::string Why;
    worldbrowser::RegionRef Ref = worldbrowser::selectReach(Session->world(), Session->settings().seed, Session->settings().depth, Cell, &Why);
    if (!Ref.valid())
        return Rejection = UTF8_TO_TCHAR(Why.c_str());
    Selection = MoveTemp(Ref);
    Browser.focus(Cell);
    Rejection.Empty();
    return FString();
}

FString UWorldBrowserFeature::CheckSelection() const
{
    const worldbrowser::Session* Session = LocalSession();
    if (!Session)
        return TEXT("THE WORLD IS NOT READY");
    return UTF8_TO_TCHAR(worldbrowser::checkRegion(Selection, Session->world(), Session->settings().seed, Session->settings().depth).c_str());
}

void UWorldBrowserFeature::SetOptions(const worldbrowser::Options& NewOptions, bool bPersist)
{
    const bool bFoliage = NewOptions.foliage != Options.foliage;
    // Write the shared [Riding] ReducedMotion only when this change toggled it.
    const bool bMotion = NewOptions.reducedMotion != Options.reducedMotion;
    bOptionsInMemory = !bPersist;
    Options = NewOptions;
    if (bPersist)
        WorldBrowserArt::SaveOptions(Options, bMotion);
    if (bFoliage && bPersist)
        WorldBrowserArt::ApplyFoliage(Options.foliage);
    if (!Options.captions)
    {
        CaptionList.Reset();
        LastCaption.Reset();
    }
    UpdateCaptions();
}

bool UWorldBrowserFeature::IsHost() const
{
    const UWorld* World = GetWorld();
    return World && (World->GetNetMode() == NM_ListenServer || World->GetNetMode() == NM_Standalone);
}

bool UWorldBrowserFeature::RequestGeneration(worldbrowser::Request Request, const worldbrowser::Settings& Proposed)
{
    APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
    UWorldBrowserRider* Rider = PC && PC->GetPawn() ? PC->GetPawn()->FindComponentByClass<UWorldBrowserRider>() : nullptr;
    if (!Rider)
        return false;
    Rider->ServerRequest(uint8(Request), int32(Proposed.seed), Proposed.depth, Proposed.target);
    return true;
}

void UWorldBrowserFeature::UpdateCaptions()
{
    const double Now = FPlatformTime::Seconds();
    CaptionList.RemoveAll([Now](const FCaption& C) { return Now - C.Shown > WorldBrowserCaptionLife; });
    const worldbrowser::Session* Session = LocalSession();
    int32 Cell = -1;
    double Bearing = 0;
    bool bOnPlanet = false;
    if (!Options.captions || !Session || !LocateRider(Cell, Bearing, bOnPlanet) || !bOnPlanet)
        return;
    // Caption what changes under the horse: a new or different sign, once.
    TSet<uint8> Active;
    for (const worldbrowser::Indicator& I : worldbrowser::Indicators::shown(Indicators.at(Session->world(), Cell)))
    {
        Active.Add(uint8(I.sign));
        // The HUD draws the sign's silhouette beside the text when shape signs are on.
        const FString Text = UTF8_TO_TCHAR(I.caption.c_str());
        FString& Last = LastCaption.FindOrAdd(uint8(I.sign));
        if (Last == Text)
            continue;
        Last = Text;
        if (CaptionList.ContainsByPredicate([&](const FCaption& C) { return C.Text == Text; }))
            continue; // Already on screen.
        CaptionList.Add({Text, I.sign, Now, I.bearing - Bearing});
        if (CaptionList.Num() > 3)
            CaptionList.RemoveAt(0);
    }
    for (auto It = LastCaption.CreateIterator(); It; ++It)
        if (!Active.Contains(It.Key()))
            It.RemoveCurrent();
}
