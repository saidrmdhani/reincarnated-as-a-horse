#pragma once

#include "Components/ActorComponent.h"
#include "CoreMinimal.h"
#include "Features/GlobeEntry/GlobeEntry.h"
#include "Features/StreamFord/StreamFord.h"
#include "Features/RegionalRide/DrainageScene.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "Tasks/Task.h"
#include "GlobeEntryActor.generated.h"

class AHorseRunner;
class AStreamWater;
class UProceduralMeshComponent;
class UMaterialInterface;
class APineCorridorTiles;
class AStreamBanks;
class ADrainageWater;

// The Unreal side of GlobeEntry. GlobeEntry.h owns the numbers; see Tools/GlobeEntry/README.md.
namespace GlobeEntryArt
{
// Server flags: -PlanetSeed=73 -PlanetDepth=4 -PlanetStep=240 (shared with PlanetGround),
// -GlobeRadiusKm=40 -GlobeRelief=0.25 and -GlobeRegion=cell,edge to force a region.
// -DrainageReplay selects the controlled post-quake cell-384 watershed; add -DrainageBefore
// for the step-874 comparison. The server replicates this choice to every client.
struct FRequest
{
    globeentry::Settings Settings;
    int32 Cell = INDEX_NONE;
    int32 Edge = INDEX_NONE;
    bool bFord = false;
    bool bDrainageReplay = false;
    bool bDrainageBefore = false;
    bool bFordClosed = false;
    float Flood = 0;
    float FordShift = 0;
};
HORSEGAME_API FRequest FromCommandLine(const TCHAR* CommandLine);

// The validated start reserved for this slot, or null if no start is assigned.
HORSEGAME_API const globeentry::Start* StartFor(const globeentry::Region& Region, int32 Slot);
} // namespace GlobeEntryArt

// The chosen region, replicated once. The server simulates the snapshot, picks the region and
// sends the settings, cell and edge (COND_InitialOnly) with the digests of its world and region.
// Every client simulates the same snapshot on a background task, rebuilds the region from the cell
// and edge, and installs it only if both digests match; otherwise it refuses, its ground never
// streams and its horse stays in the arena.
UCLASS()
class HORSEGAME_API AGlobeEntryRegion : public AActor
{
    GENERATED_BODY()
public:
    AGlobeEntryRegion();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    static AGlobeEntryRegion* Find(const UWorld* World);

    // Server only, before BeginPlay. Simulates and selects.
    void Configure(const GlobeEntryArt::FRequest& Request);

private:
    UPROPERTY(Replicated)
    uint32 Seed = 73;
    UPROPERTY(Replicated)
    int32 Depth = 4;
    UPROPERTY(Replicated)
    int32 Step = 240;
    UPROPERTY(Replicated)
    double RadiusMetres = 40000;
    UPROPERTY(Replicated)
    double Relief = 0.25;
    UPROPERTY(Replicated)
    int32 Cell = INDEX_NONE;
    UPROPERTY(Replicated)
    int32 Edge = INDEX_NONE;
    UPROPERTY(Replicated)
    uint64 WorldDigest = 0;
    UPROPERTY(Replicated)
    uint64 RegionDigest = 0;
    UPROPERTY(Replicated)
    bool bFord = false;
    UPROPERTY(Replicated)
    bool bFordClosed = false;
    UPROPERTY(Replicated)
    float Flood = 0;
    UPROPERTY(Replicated)
    float FordShift = 0;
    UPROPERTY(Replicated)
    uint64 FordDigest = 0;
    UPROPERTY(Replicated)
    bool bDrainageReplay = false;
    UPROPERTY(Replicated)
    bool bDrainageBefore = false;
    UPROPERTY(Replicated)
    uint64 DrainageDigest = 0;

    // Client only: the far field around this player's horse, rebuilt on a background task when the
    // horse moves away from its centre. Visual only, no collision.
    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Far = nullptr;

    UPROPERTY()
    TObjectPtr<UMaterialInterface> Paint = nullptr;
    UPROPERTY()
    TObjectPtr<AStreamWater> WaterActor = nullptr;

    struct FPrepared
    {
        planetground::Snapshot Snap;
        globeentry::Region Region;
        stream::Built Ford;
        std::shared_ptr<const regionalride::DrainageScene> Drainage;
    };
    globeentry::Settings MakeSettings() const;
    void Finish(FPrepared Prepared, double Seconds);
    void UpdateFar();

    FPrepared Simulated; // The server's, from Configure.
    UE::Tasks::TTask<FPrepared> Simulation;
    UE::Tasks::TTask<globeentry::Far> FarBuild;
    double SimulationStart = 0;
    FVector2D FarCentre = FVector2D::ZeroVector;
    bool bHaveFar = false;
};

// Per horse, added by the server. The server moves the horse to its start once both the server and
// the owning client have streamed ground there, so it never lands on missing collision.
UCLASS()
class HORSEGAME_API UGlobeEntryRider : public UActorComponent
{
    GENERATED_BODY()
public:
    UGlobeEntryRider();
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    // Which start this horse takes, from 0. INDEX_NONE until the server assigns it.
    UPROPERTY(Replicated)
    int32 Slot = INDEX_NONE;
    UPROPERTY(Replicated)
    uint32 ReservationRevision = 0;

    // True once the server has moved the horse to its start.
    UPROPERTY(Replicated)
    bool bPlaced = false;

    UFUNCTION(Server, Reliable)
    void ServerGroundReady(int32 ReadySlot, uint32 ReadyRevision);

    // This peer has seen the horse at its start after the server placed it.
    bool HasArrived() const { return bArrived; }

private:
    bool bArrived = false;     // Every peer, local only.
    bool bClientReady = false; // Server: the owning client has ground at the start.
    bool bLoggedWaiting = false;
    int32 ReportedSlot = INDEX_NONE;
    uint32 ReportedRevision = 0;
    double ReservationExpires = 0;
    double NextReservationTry = 0;
};

// Opt-in: -PastureFeatures=GroundStreaming,GlobeEntry on the server and every client, on the
// default Entry map. Streams planet ground from a watershed region through GroundStreaming and
// moves each horse onto its start. Entry without the flag, Pine Valley and the Planet globe are
// unchanged.
UCLASS()
class HORSEGAME_API UGlobeEntryFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void HorseReady(AHorseRunner& Horse) override;

    // Called by the region actor on each peer once it holds the region.
    void Install(globeentry::Region InRegion, std::shared_ptr<const stream::Ground> InFord,
                 std::shared_ptr<const regionalride::DrainageScene> InDrainage = {});
    // Called instead of Install when this peer's world or region differs from the server's.
    void Refuse(const FString& Why);

    bool IsReady() const { return Region.ok() && Region.ground != nullptr; }
    bool IsRefused() const { return bRefused; }
    const globeentry::Region& GetRegion() const { return Region; }
    const stream::Ground* GetFord() const { return Ford.get(); }

    // Server: find a validated start that no live rider has reserved.
    int32 AvailableStart(const AHorseRunner& Arriving) const;

    // Logs what the planet says at a world position: the developer readout.
    void LogReadout(const FVector& World) const;

private:
    void ApplyDressing(streaming::TileKey Key, const genfield::Field& Field);
    void RetireDressing(streaming::TileKey Key);
    UPROPERTY() TObjectPtr<APineCorridorTiles> CorridorTiles = nullptr;
    UPROPERTY() TObjectPtr<AStreamBanks> BankTiles = nullptr;
    UPROPERTY() TObjectPtr<ADrainageWater> DrainageWater = nullptr;
    bool bDressingAttempted = false;
    bool bWantsDressing = false;
    globeentry::Region Region;
    genfield::Field StreamField;
    std::shared_ptr<const stream::Ground> Ford;
    std::shared_ptr<const regionalride::DrainageScene> Drainage;
    bool bRefused = false;
};
