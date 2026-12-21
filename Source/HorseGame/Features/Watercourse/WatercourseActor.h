#pragma once

#include "CoreMinimal.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/Watercourse/Watercourse.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "WatercourseActor.generated.h"

class UAudioComponent;
class UBoxComponent;
class UInstancedStaticMeshComponent;
class UProceduralMeshComponent;

// The Unreal side of the watercourse. Watercourse.h owns the numbers; see Tools/Watercourse/README.md.
namespace WatercourseArt
{
// What the server reads: -WatercourseSeed=N (0: the field's seed) -WatercourseSeason=Wet|Dry|Cycle|DryThenWet
// -WatercourseStep=N (the step to start from) -WatercourseRate=S (seconds per step, 0 holds the step)
// -WatercourseClosed (the authored test basin has no outlet; planet ground uses the simulator's).
struct FRequest
{
    uint32 Seed = 0;
    course::Season Season = course::Season::Cycle;
    int32 Step = 0;
    float Rate = 1;
    bool bClosed = false;
};
HORSEGAME_API FRequest FromCommandLine(const TCHAR* CommandLine);
HORSEGAME_API bool ParseSeason(const FString& Name, course::Season& Out);

// The hydrology every peer derives: authored on the test field, from the simulation on planet ground.
HORSEGAME_API course::Hydrology HydrologyFor(const genfield::Field& Field, const FRequest& Request, const UWorld* World);

// A box's transform and half extents for a bog wall.
HORSEGAME_API FTransform WallTransform(const course::Blocker& Wall, FVector& OutExtent);
} // namespace WatercourseArt

// The server's water clock: the step of the season replay and the digest of that state. Both
// replicate together, so a client compares like with like.
USTRUCT()
struct FWatercourseClock
{
    GENERATED_BODY()
    UPROPERTY()
    int32 Step = 0;
    UPROPERTY()
    uint64 StateDigest = 0;
};

// The watercourse's request (once), the server's ground digest and its water clock. Every peer
// carves the same network into the same field and replays the same seasons to the replicated step,
// so only these numbers cross the network. Every peer, the dedicated server included, also builds
// the bog walls here as named, net-addressable static boxes.
UCLASS(NotPlaceable)
class HORSEGAME_API AWatercourse : public AActor
{
    GENERATED_BODY()
public:
    AWatercourse();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    static AWatercourse* Find(const UWorld* World);

    // Server only, before FinishSpawning.
    void Configure(const WatercourseArt::FRequest& Request);
    void SetServerGroundDigest(uint64 Digest) { ServerGroundDigest = Digest; }
    // Server only: publish the step and its state digest together.
    void Publish(int32 Step, uint64 Digest);

    uint64 GetServerGroundDigest() const { return ServerGroundDigest; }
    const FWatercourseClock& GetClock() const { return Clock; }
    WatercourseArt::FRequest GetRequest() const;

    // Every peer, once the network is built.
    void BuildWalls(const course::Ground& Ground);
    int32 WallCount() const { return Walls.Num(); }
    bool IsWall(const UPrimitiveComponent* Component) const;

private:
    UPROPERTY(ReplicatedUsing = OnRep_Request)
    uint32 Seed = 0;
    UPROPERTY(ReplicatedUsing = OnRep_Request)
    uint8 Season = uint8(course::Season::Cycle);
    UPROPERTY(ReplicatedUsing = OnRep_Request)
    bool bClosed = false;
    UPROPERTY(Replicated)
    float Rate = 1;
    UPROPERTY(ReplicatedUsing = OnRep_Ground)
    uint64 ServerGroundDigest = 0;
    UPROPERTY(ReplicatedUsing = OnRep_Clock)
    FWatercourseClock Clock;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UBoxComponent>> Walls;

    UFUNCTION()
    void OnRep_Request();
    UFUNCTION()
    void OnRep_Ground();
    UFUNCTION()
    void OnRep_Clock();
    void Hand();

    int32 StartStep = 0;
    float Carry = 0;
};

// Client-local water: the sheets on Pine Valley's Stream material, the falls' curtain, reeds and
// exposed roots, foam strands, ripples, eddies, the splash fan, mist, wakes and the water voices.
// No collision; the ground is the field's and the bog walls are AWatercourse's.
UCLASS(NotPlaceable)
class HORSEGAME_API AWatercourseWater : public AActor
{
    GENERATED_BODY()
public:
    AWatercourseWater();
    // The ground once; the flow whenever the step changes.
    void Build(const course::Ground& Ground, const genfield::Field& Field);
    void Show(const course::Ground& Ground, const course::Flow& Flow);
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

    // Effects and voices from the flow this actor last showed (voices are heard only where audio renders).
    int32 EffectCount() const { return static_cast<int32>(Effects.size()); }
    int32 VoiceCount() const { return VoiceTotal; }

private:
    void Sheets(const course::Ground& Ground, const course::Flow& Flow);
    void Voices(const course::Ground& Ground, const course::Flow& Flow);

    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Water;
    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Dressing;
    UPROPERTY()
    TObjectPtr<UInstancedStaticMeshComponent> Foam;
    UPROPERTY()
    TObjectPtr<UInstancedStaticMeshComponent> Rings;
    UPROPERTY()
    TObjectPtr<UInstancedStaticMeshComponent> Drops;
    UPROPERTY(Transient)
    TMap<int32, TObjectPtr<UAudioComponent>> Sounds;

    std::vector<course::Effect> Effects;
    const course::Ground* Shown = nullptr;
    const genfield::Field* FieldShown = nullptr;
    uint64 SheetKey = 0;
    float Clock = 0;
    int32 VoiceTotal = 0;
    // Lattice corners near enough to water to need a sheet answer, for the network in CandidatesFor.
    TBitArray<> Candidates;
    const course::Ground* CandidatesFor = nullptr;
    int64 CandidateColumns = 0;
    TMap<TWeakObjectPtr<AActor>, float> Wakes;
    struct FWakeRing
    {
        FVector Location;
        FVector Drift;
        float Age = 0;
    };
    TArray<FWakeRing> WakeRings;
};

// Opt-in: -PastureFeatures=GenerationField,Watercourse (add PlanetGround to carve planet ground,
// Weather for the water voices) on the server and every client, with -FieldPatches=4x4.
// Enable it instead of StreamFord, not with it.
UCLASS()
class HORSEGAME_API UWatercourseFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
    virtual void OnWorldBeginPlay(UWorld& World) override;

    // Called by the definition actor on each peer.
    void SetRequest(const WatercourseArt::FRequest& InRequest);
    void ServerGroundArrived(uint64 Digest);
    void ClockArrived(const FWatercourseClock& Clock);
    // Server only: the clock moved on.
    void AdvanceTo(int32 Step);

    // The carved network on this peer, or null before the field builds with it or if refused.
    const course::Ground* GetNetwork() const { return Built.get(); }
    bool IsReady() const { return Built != nullptr && bApplied; }
    // What is wet now on this peer, and at which step.
    const course::Flow& GetFlow() const { return Flow; }
    const course::State& GetState() const { return State; }
    int32 GetStep() const { return State.step; }
    uint64 GetGroundDigest() const { return LocalGroundDigest; }
    uint64 GetStateDigest() const { return LocalStateDigest; }
    // False only on a client whose ground or water state differs from the server's at the same step.
    bool DigestsMatch() const;
    // Water and footing at a world position; dry and firm before the network exists.
    stream::Water WaterAt(const FVector& World) const;
    course::Footing FootingAt(const FVector& World) const;
    // Read-only query for other water slices (#36): the nearest channel within Reach cm of its water's
    // edge, with centre line, width, depth, level and flow now. found is false before the network exists.
    course::Ground::Channel ChannelAt(const FVector& World, double Reach = 0) const
    {
        return IsReady() && !Flow.fill.empty() ? Built->channelAt(World.X, World.Y, Flow, Reach) : course::Ground::Channel{};
    }
    const AWatercourseWater* GetWaterActor() const { return WaterActor; }

    // For a slice that wraps this network's ground in the field (Upheaval, #42). Unwrap returns the
    // ground a wrapper wraps, so the network still counts as applied under it. The filter edits the
    // flow every peer shows and answers with after each step (a landslide drying a reach below its
    // dam); call Refilter when what it does changes. Neither touches the water state or its digest.
    using FUnwrap = TFunction<const genfield::Ground*(const genfield::Ground&)>;
    using FFlowFilter = TFunction<void(const course::Ground&, course::Flow&)>;
    void SetUnwrap(FUnwrap InUnwrap) { Unwrap = MoveTemp(InUnwrap); }
    void SetFlowFilter(FFlowFilter InFilter) { FlowFilter = MoveTemp(InFilter); }
    void Refilter()
    {
        if (IsReady())
            Replay(State.step);
    }

private:
    bool Fill(genfield::Field& Next);
    void Applied(AGenerationField& Field);
    void Replay(int32 Step);

    FGenerationFieldSource Previous;
    FUnwrap Unwrap;
    FFlowFilter FlowFilter;
    WatercourseArt::FRequest Request;
    bool bHasRequest = false;
    bool bServer = false;
    bool bApplied = false;
    bool bRefusedLogged = false;
    bool bApplyQueued = false;
    bool bExclusive = true;
    uint64 LocalGroundDigest = 0;
    uint64 ServerGroundDigest = 0;
    uint64 LocalStateDigest = 0;
    FWatercourseClock ServerClock;
    bool bHasClock = false;
    int32 WantedStep = 0;
    course::State State;
    course::Flow Flow;
    std::shared_ptr<const course::Ground> Built;
    const genfield::Ground* BuiltOn = nullptr;
    TArray<double> BuiltLayout;
    uint64 BuiltSeed = 0;
    FIntPoint BuiltPatches = FIntPoint::ZeroValue;
    genfield::Field BuiltField;

    UPROPERTY()
    TObjectPtr<AWatercourseWater> WaterActor;
    UPROPERTY()
    TObjectPtr<AWatercourse> Definition;
};
