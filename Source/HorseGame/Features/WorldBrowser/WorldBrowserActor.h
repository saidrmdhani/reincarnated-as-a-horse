#pragma once

#include "Components/ActorComponent.h"
#include "CoreMinimal.h"
#include "Features/WorldBrowser/WorldBrowser.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "WorldBrowserActor.generated.h"

class AHorseRunner;
class SWidget;

// The Unreal side of WorldBrowser. WorldBrowser.h owns the rules; see Tools/WorldBrowser/README.md.
namespace WorldBrowserArt
{
// Server flags: -PlanetSeed=73 -PlanetDepth=4 -PlanetStep=240 (shared with PlanetGround and
// GlobeEntry), -WorldBrowserFrameMs=1.5 (stepping per frame), -WorldBrowserBudgetMs=N (total new
// stepping this run, then a budget stop), -WorldBrowserPersist and -WorldBrowserSave=Name.
struct FServerConfig
{
    worldbrowser::Settings Settings;
    double FrameMs = 1.5;
    double BudgetMs = 0;
    bool bPersist = false;
    FString SavePath;
};
HORSEGAME_API FServerConfig FromCommandLine(const TCHAR* CommandLine);

// Local options in GameUserSettings [WorldBrowser]. Reduced motion is the same setting as the
// TrailMenu's REDUCED MOTION ([Riding] ReducedMotion), so the riding camera follows it too.
HORSEGAME_API worldbrowser::Options LoadOptions();
HORSEGAME_API void SaveOptions(const worldbrowser::Options& Options, bool bWriteMotion);
// Applies the foliage option to Unreal's foliage and grass density scalability.
HORSEGAME_API void ApplyFoliage(int32 Foliage);
} // namespace WorldBrowserArt

// The shared generation: settings, progress, pause and save state, replicated to everyone. The
// server steps its world under a frame budget and publishes a digest at each save point; every
// client steps its own copy to the same step and compares. Only the server changes the settings.
UCLASS()
class HORSEGAME_API AWorldBrowserState : public AActor
{
    GENERATED_BODY()
public:
    AWorldBrowserState();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    static AWorldBrowserState* Find(const UWorld* World);

    // Server only, before BeginPlay.
    void Configure(const WorldBrowserArt::FServerConfig& Config, bool bGroundDependsOnWorld);

    // Server only. Empty when accepted, otherwise why it was refused.
    FString HandleRequest(bool bFromHost, worldbrowser::Request Request, const worldbrowser::Settings& Proposed);

    worldbrowser::Settings GetSettings() const;
    int32 GetCompletedStep() const { return CompletedStep; }
    int32 GetGeneration() const { return Generation; }
    bool IsPaused() const { return bPaused; }
    bool IsBudgetStopped() const { return bBudgetStop; }
    bool DoesGroundDepend() const { return bGroundDepends; }
    const FString& GetStatus() const { return Status; }
    const FString& GetSaveStatus() const { return SaveStatus; }

    // This peer's own copy of the world: authoritative on the server, rebuilt on clients.
    const worldbrowser::Session* LocalSession() const { return Session.Get(); }
    // Client: the local world matched the server's digest at the latest checked step. Server: true.
    bool IsVerified() const { return bVerified; }
    int32 VerifiedStep() const { return CheckedStep; }
    bool IsDesynced() const { return bDesynced; }

private:
    UPROPERTY(Replicated)
    int32 Seed = 73;
    UPROPERTY(Replicated)
    int32 Depth = 4;
    UPROPERTY(Replicated)
    int32 Target = 240;
    UPROPERTY(Replicated)
    int32 Generation = 0;
    UPROPERTY(Replicated)
    int32 CompletedStep = 0;
    UPROPERTY(Replicated)
    bool bPaused = false;
    UPROPERTY(Replicated)
    bool bBudgetStop = false;
    UPROPERTY(Replicated)
    bool bGroundDepends = false;
    UPROPERTY(Replicated)
    int32 DigestStep = -1;
    UPROPERTY(Replicated)
    uint64 Digest = 0;
    UPROPERTY(Replicated)
    FString Status;
    UPROPERTY(Replicated)
    FString SaveStatus;

    WorldBrowserArt::FServerConfig Config;
    TUniquePtr<worldbrowser::Session> Session;
    int32 SessionGeneration = -1;
    double BudgetSpent = 0;
    int32 LastSavedStep = -1;
    bool bVerified = false;
    bool bDesynced = false;
    int32 CheckedStep = -1;

    void StartServer();
    void TickServer();
    void TickClient();
    void Publish(); // Server: digest, status and save at a completed step.
    void Save();
    void RefreshStatus();
};

// Per horse, added by the server. The owning player's requests to pause, resume or replace the
// generation go through here; the server answers each one.
UCLASS()
class HORSEGAME_API UWorldBrowserRider : public UActorComponent
{
    GENERATED_BODY()
public:
    UWorldBrowserRider();

    UFUNCTION(Server, Reliable)
    void ServerRequest(uint8 Kind, int32 NewSeed, int32 NewDepth, int32 NewTarget);

    UFUNCTION(Client, Reliable)
    void ClientReply(uint8 Kind, bool bAccepted, const FString& Reason);

    // Owning client: answers received so far, and the last one.
    int32 Replies = 0;
    int32 Accepted = 0;
    FString LastReason;
};

// Opt-in: -PastureFeatures=WorldBrowser on the server and every client (add GroundStreaming,GlobeEntry
// to locate the rider on the planet). Adds WORLD BROWSER to the TrailMenu's Escape menu and riding
// captions. No new keys, nothing in the world, and the other modes are unchanged.
UCLASS()
class HORSEGAME_API UWorldBrowserFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    UWorldBrowserFeature();
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void HorseReady(AHorseRunner& Horse) override;

    // The provider seam for sibling slices (Strata #34, Watercourse #35, LocalSky #40): a provider
    // with an existing id replaces the default that reads the planet snapshot.
    void RegisterLayer(std::shared_ptr<const worldbrowser::LayerProvider> Provider) { Layers.add(std::move(Provider)); }
    void RegisterIndicator(std::shared_ptr<const worldbrowser::IndicatorProvider> Provider) { Indicators.add(std::move(Provider)); }
    const worldbrowser::Layers& GetLayers() const { return Layers; }
    const worldbrowser::Indicators& GetIndicators() const { return Indicators; }

    // The local world, or null before the state replicates.
    const worldbrowser::Session* LocalSession() const;

    // Where the local rider is: the planet cell under the horse and the camera's bearing from north.
    // bOnPlanet is false without GlobeEntry; the cell is then the first place to ride.
    bool LocateRider(int32& Cell, double& Bearing, bool& bOnPlanet) const;

    // Opens the browser on the orbit globe at the rider's cell (with a widget when rendering).
    bool OpenBrowser();
    // Returns to the rider and restores the camera yaw the browser opened with.
    void CloseBrowser();
    bool IsBrowserOpen() const { return Browser.open(); }
    worldbrowser::Browser& GetBrowser() { return Browser; }
    void ZoomIn();
    void ZoomOut();
    double DisplayZoom(double Now) const { return Zoom.at(Now); }

    // The layer shown on the map, from the visible list.
    TArray<const worldbrowser::LayerProvider*> VisibleLayers() const;
    const worldbrowser::LayerProvider* CurrentLayer() const;
    bool SetLayer(const FString& Id);
    void CycleLayer(int32 Delta);
    bool IsInspecting() const { return bInspect; }
    void SetInspecting(bool bOn);

    // Selects the reach at a cell and follows its outlet. Empty when selected, otherwise why not.
    FString SelectReach(int32 Cell);
    // Empty while the selection still matches the local world; otherwise why it was rejected.
    FString CheckSelection() const;
    const worldbrowser::RegionRef& GetSelection() const { return Selection; }
    FString LastRejection() const { return Rejection; }

    const worldbrowser::Options& GetOptions() const { return Options; }
    // bPersist writes the options to GameUserSettings; probes keep them in memory only.
    void SetOptions(const worldbrowser::Options& NewOptions, bool bPersist = true);

    // Host-only generation controls. Sends the request to the server; the answer arrives on the rider.
    bool RequestGeneration(worldbrowser::Request Request, const worldbrowser::Settings& Proposed = {});
    bool IsHost() const;

    // Riding captions currently on screen (newest last), and when each appeared.
    struct FCaption
    {
        FString Text;
        worldbrowser::Sign Sign = worldbrowser::Sign::Wind;
        double Shown = 0;
        double Angle = 0; // For the wind arrow: degrees clockwise from the camera's heading.
    };
    const TArray<FCaption>& Captions() const { return CaptionList; }
    void UpdateCaptions();

private:
    worldbrowser::Layers Layers = worldbrowser::Layers::defaults();
    worldbrowser::Indicators Indicators = worldbrowser::Indicators::defaults();
    worldbrowser::Browser Browser;
    worldbrowser::ZoomAnim Zoom;
    worldbrowser::RegionRef Selection;
    worldbrowser::Options Options;
    FString LayerId = TEXT("biome");
    FString Rejection;
    bool bInspect = false;
    bool bOptionsInMemory = false; // Set by probes: options not persisted and not refreshed.
    FRotator OpenedRotation = FRotator::ZeroRotator;
    TArray<FCaption> CaptionList;
    TMap<uint8, FString> LastCaption;
    TSharedPtr<SWidget> Widget;
    TSharedPtr<SWidget> Hud;
    FTimerHandle AttachTimer;
    FTimerHandle CaptionTimer;

    void Attach();
    void ShowWidget(bool bShow);
    // Development only (-WorldBrowserReview): opens every page and captures it. See review.sh.
    void RunReview();
    FTimerHandle ReviewTimer;
    int32 ReviewStage = 0;
    double ReviewWait = 0;
};
