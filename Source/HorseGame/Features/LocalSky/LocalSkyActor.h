#pragma once

#include "Components/ActorComponent.h"
#include "CoreMinimal.h"
#include "Features/LocalSky/LocalSky.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Info.h"
#include "Tasks/Task.h"
#include "LocalSkyActor.generated.h"

class UCanvas;
class UMaterialInstanceDynamic;
class UProceduralMeshComponent;

// The Unreal side of LocalSky. LocalSky.h owns the numbers; see Tools/LocalSky/README.md.
namespace LocalSkyArt
{
// What the server reads. The planet flags are PlanetGround's, so both slices see one world:
//   -PlanetSeed=73 -PlanetDepth=4 -PlanetStep=240 -PlanetAnchor=face,u,v
//   -LocalSkyStart=<step|rain|storm|snow|eclipse> -LocalSkyFraction=0.25 -LocalSkyStepSeconds=150
//   -LocalSkyReview
struct FRequest
{
    uint32 Seed = 73;
    int32 Depth = 4;
    int32 Step = 240;
    bool bHasAnchor = false;
    planetground::Anchor Anchor;
    FString Start;          // Empty: the snapshot step. A number, or rain, storm, snow or eclipse.
    float Fraction = 0.25f; // Of the start step: a quarter step after the snapshot is mid-morning.
    float StepSeconds = 150; // Real seconds per six-hour step: a ten-minute day. 0 holds the clock.
    bool bReview = false;
};
HORSEGAME_API FRequest FromCommandLine(const TCHAR* CommandLine);

// This peer's settings: localsky.Quality (or sg.EffectsQuality), Riding.ReducedMotion, and muted
// sound (-nosound, a zero volume multiplier or localsky.Cues 1).
HORSEGAME_API localsky::Access AccessNow();

// How far past the snapshot a clock may be set: the tracker replays every step in between.
inline constexpr int32 kMaxAhead = 600;
// Server rule for a requested clock: within the tracked range and a finite fraction in [0, 1).
HORSEGAME_API bool ValidClock(int32 BaseStep, int32 Step, float Fraction);
// Server rule for a clock rate: 0 holds the clock; otherwise one second to a day per step, so the
// trackers can always keep up.
HORSEGAME_API bool ValidStepSeconds(float StepSeconds);
// Riders may jump the clock this often at most: a jump searches up to 200 steps on the server.
inline constexpr double kJumpCooldownSeconds = 3;

enum class EJump : uint8
{
    Rain,
    Storm,
    Snow,
    Eclipse,
    Count
};
} // namespace LocalSkyArt

// The shared clock. Every peer derives the same sky and weather from it and the snapshot.
USTRUCT()
struct FLocalSkyClock
{
    GENERATED_BODY()

    UPROPERTY()
    int32 Step = 0;
    UPROPERTY()
    float Fraction = 0;
    // Server time at which Step + Fraction held.
    UPROPERTY()
    double Start = 0;
    // Real seconds per simulation step. Zero holds the clock.
    UPROPERTY()
    float StepSeconds = 0;
    // Show the #69/#70 review afternoon instead of the physical sky. History is untouched.
    UPROPERTY()
    bool bReview = false;
    // Bumped by every change.
    UPROPERTY()
    int32 Serial = 0;

    void At(double Time, int32& OutStep, double& OutFraction) const;
};

// One per world, spawned by the server and relevant to everyone. Replicates the snapshot inputs
// once and the clock on change. Each peer simulates the snapshot, keeps a tracker one step ahead
// of the clock, and logs the state digest whenever the clock changes.
UCLASS()
class HORSEGAME_API ALocalSkyState : public AInfo
{
    GENERATED_BODY()
public:
    ALocalSkyState();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    static ALocalSkyState* Find(const UWorld* World);

    // Server only, before BeginPlay: simulate the snapshot and set the starting clock.
    void Configure(const LocalSkyArt::FRequest& Request);

    // Server only. Each returns false, logs and counts a refusal when the request is invalid.
    bool SetClock(int32 Step, float Fraction, const TCHAR* Who);
    bool Jump(LocalSkyArt::EJump What, const TCHAR* Who);
    void SetReview(bool bReview);
    void SetRunning(float StepSeconds);
    // Server: true, and starts the cooldown, if a rider may jump now. Counts a refusal otherwise.
    bool RiderMayJump();

    // This peer holds the snapshot and the tracker has reached the clock's current step.
    bool IsReady() const;
    bool IsDesynced() const { return bDesynced; }
    // The state at the clock's current time (or at its base, Step + Fraction).
    bool StateNow(localsky::State& Out) const;
    bool StateAtClock(localsky::State& Out) const;
    const localsky::History* GetHistory() const { return Tracker ? &Tracker->history() : nullptr; }
    planetground::Anchor Place() const { return {int32(Face), U, V}; }
    int32 GetBaseStep() const { return BaseStep; }

    UPROPERTY(Replicated)
    FLocalSkyClock Clock;
    // The server's state digest at Clock.Step + Clock.Fraction, and its history digest up to
    // Clock.Step. Clients compare their own with these.
    UPROPERTY(Replicated)
    uint64 ClockDigest = 0;
    UPROPERTY(Replicated)
    uint64 HistoryDigest = 0;
    // The clock serial the two digests describe.
    UPROPERTY(Replicated)
    int32 DigestSerial = 0;
    // Refused requests, for probes.
    UPROPERTY(Replicated)
    int32 Refusals = 0;

private:
    UPROPERTY(Replicated)
    uint32 Seed = 0;
    UPROPERTY(Replicated)
    int32 Depth = 4;
    UPROPERTY(Replicated)
    int32 BaseStep = 0;
    UPROPERTY(Replicated)
    uint8 Face = 0;
    UPROPERTY(Replicated)
    double U = 0;
    UPROPERTY(Replicated)
    double V = 0;
    UPROPERTY(Replicated)
    uint64 WorldDigest = 0;

    void Install(planetground::Snapshot Snap, double Seconds);
    bool Catch(int32 Target, int32 Budget);
    void Publish();     // Server: digests for the current clock, and the Weather preset.
    void ApplyWeather(bool bSettle);
    void Announce();    // Every peer: log the state at the clock once it is reached.
    // The clock now, held at the last tracked step: a running clock never outruns kMaxAhead.
    void ClockNow(int32& Step, double& Fraction) const;

    planetground::Snapshot Snap;
    TUniquePtr<localsky::Tracker> Tracker;
    UE::Tasks::TTask<planetground::Snapshot> Simulation;
    double SimulationStart = 0;
    bool bDesynced = false;
    int32 Announced = -1;
    int32 Published = -1;
    uint8 LastPreset = 255;
    float WeatherCheck = 0;
    int32 SettleSerial = 1; // The clock serial whose weather shows at once (start, set or jump).
    double NextRiderJump = 0;
};

// Lets the owning player ask the server to move the shared clock (horse.LocalSky ...).
UCLASS()
class HORSEGAME_API ULocalSkyRemote : public UActorComponent
{
    GENERATED_BODY()
public:
    UFUNCTION(Server, Reliable)
    void ServerSetClock(int32 Step, float Fraction);
    UFUNCTION(Server, Reliable)
    void ServerJump(uint8 What);
    UFUNCTION(Server, Reliable)
    void ServerSetReview(bool bReview);
    // Real seconds per step; 0 holds the sky.
    UFUNCTION(Server, Reliable)
    void ServerSetRunning(float StepSeconds);
};

// Rendered peers only: the sky over the rider (stars, nearby bodies, the moon and its phase, the
// eclipse corona and low-poly clouds), the physical sky handed to Weather and MeadowLight, and
// on-screen cues for sounds when muted or with reduced motion.
UCLASS(NotPlaceable)
class ALocalSkyDome : public AActor
{
    GENERATED_BODY()
public:
    ALocalSkyDome();
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

    // What this peer shows now. Valid once the state is ready.
    const localsky::View& Showing() const { return View; }
    bool IsShowing() const { return bShowing; }

private:
    void BuildStars(int32 Count);
    void BuildClouds(const localsky::State& State, int32 Puffs);
    void PlaceMoon(const localsky::State& State, const FVector& Eye);
    void PlaceCorona(const localsky::State& State, const FVector& Eye);
    void DrawCues(UCanvas* Canvas, APlayerController* PC);
    UMaterialInstanceDynamic* Tint(const FLinearColor& Color);
    // Every dynamic material this dome made, kept alive. Stars use 0-2; the moon's lit side,
    // dark side, the planets and the corona use BodyTints.

    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Stars;
    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Moon;
    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Corona;
    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Clouds;
    UPROPERTY()
    TArray<TObjectPtr<UMaterialInstanceDynamic>> Tints;
    UPROPERTY()
    TArray<TObjectPtr<UMaterialInstanceDynamic>> StarTints;
    UPROPERTY()
    TArray<TObjectPtr<UMaterialInstanceDynamic>> BodyTints;

    localsky::View View;
    bool bShowing = false;
    int32 BuiltStars = -1;
    uint32 BuiltClouds = ~0u;
    bool bMirror = false;
    float CloudTurn = 0;
    FVector BuiltMoonDir = FVector::ZeroVector, BuiltSunDir = FVector::ZeroVector;
    int32 BuiltMoonSegments = 0;
    bool bBuiltNight = false;
    float LightPush = 0;
    FDelegateHandle DrawHandle;
};

// Opt-in: -PastureFeatures=LocalSky on the server and every client.
UCLASS()
class HORSEGAME_API ULocalSkyFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void HorseReady(AHorseRunner& Horse) override;
};
