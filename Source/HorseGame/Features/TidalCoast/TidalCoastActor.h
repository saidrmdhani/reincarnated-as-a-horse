#pragma once

#include "CoreMinimal.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/TidalCoast/TidalCoast.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "TidalCoastActor.generated.h"

class UAudioComponent;
class UBoxComponent;
class UInstancedStaticMeshComponent;
class UProceduralMeshComponent;

// The Unreal side of the tidal coast. TidalCoast.h owns the numbers; see Tools/TidalCoast/README.md.
namespace TidalCoastArt
{
// What the server reads: -TidalCoastSeed=N (0: the field's seed; wall and kit ids only)
// -TidalCoastStep=N (the tide step to start from) -TidalCoastRate=S (seconds per step, 0 holds it)
// -TidalCoastAt=High|Low (start at the spring high or low water instead of -TidalCoastStep).
struct FRequest
{
    uint32 Seed = 0;
    int32 Step = 0;
    float Rate = 1;
    int32 At = 0; // 0 the given step, 1 spring high water, -1 spring low water.
};
HORSEGAME_API FRequest FromCommandLine(const TCHAR* CommandLine);

// The site every peer derives: authored on the test field, from the simulation on planet ground.
HORSEGAME_API coast::Site SiteFor(const genfield::Field& Field, const UWorld* World);

// A box's transform and half extents for a wall.
HORSEGAME_API FTransform WallTransform(const coast::Wall& Wall, FVector& OutExtent);

// The sea sheet as one mesh section, coloured by depth (coast::waterColour), foam in alpha.
HORSEGAME_API void ToSection(const std::vector<stream::WaterVertex>& Sheet, TArray<FVector>& Vertices, TArray<int32>& Triangles,
                             TArray<FVector>& Normals, TArray<FColor>& Colours);
} // namespace TidalCoastArt

// The server's tide clock: the step and the digest of the tide at that step. Both replicate
// together, so a client compares like with like.
USTRUCT()
struct FTidalCoastClock
{
    GENERATED_BODY()
    UPROPERTY()
    int32 Step = 0;
    UPROPERTY()
    uint64 TideDigest = 0;
};

// The coast's request (once), the server's ground digest and its tide clock. Every peer carves the
// same coast into the same field and reads the tide at the replicated step, so only these numbers
// cross the network. Every peer, the dedicated server included, also builds the walls here as named,
// net-addressable static boxes: rim walls always on, closure walls on only while the shortcut is shut.
UCLASS(NotPlaceable)
class HORSEGAME_API ATidalCoast : public AActor
{
    GENERATED_BODY()
public:
    ATidalCoast();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    static ATidalCoast* Find(const UWorld* World);

    // Server only, before FinishSpawning.
    void Configure(const TidalCoastArt::FRequest& Request);
    void SetServerGroundDigest(uint64 Digest) { ServerGroundDigest = Digest; }
    // Server only: publish the step and its tide digest together.
    void Publish(int32 Step, uint64 Digest);

    uint64 GetServerGroundDigest() const { return ServerGroundDigest; }
    const FTidalCoastClock& GetClock() const { return Clock; }
    TidalCoastArt::FRequest GetRequest() const;

    // Every peer, once the coast is built; then whenever the tide moves.
    void BuildWalls(const coast::Ground& Ground);
    void ClearWalls();
    void SetClosed(bool bInClosed);
    bool IsClosedHere() const { return bClosedHere; }
    int32 RimWallCount() const { return RimWalls.Num(); }
    int32 ClosureWallCount() const { return ClosureWalls.Num(); }
    bool IsClosureWall(const UPrimitiveComponent* Component) const;
    bool IsRimWall(const UPrimitiveComponent* Component) const;
    // Closure walls whose collision is on now.
    int32 ClosureWallsBlocking() const;

private:
    UPROPERTY(ReplicatedUsing = OnRep_Request)
    uint32 Seed = 0;
    UPROPERTY(Replicated)
    float Rate = 1;
    UPROPERTY(ReplicatedUsing = OnRep_Ground)
    uint64 ServerGroundDigest = 0;
    UPROPERTY(ReplicatedUsing = OnRep_Clock)
    FTidalCoastClock Clock;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UBoxComponent>> RimWalls;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UBoxComponent>> ClosureWalls;

    UFUNCTION()
    void OnRep_Request();
    UFUNCTION()
    void OnRep_Ground();
    UFUNCTION()
    void OnRep_Clock();
    void Hand();
    UBoxComponent* AddWall(const coast::Wall& Wall, const TCHAR* Prefix);

    int32 StartStep = 0;
    int32 StartAt = 0;
    float Carry = 0;
    bool bClosedHere = false;
};

// Client-local sea: the depth-coloured sheet on Pine Valley's Stream material, the water and ground
// skirts at the field's cut edges, breakers, wave crests and the foam line, the strandline kit
// (wrack, kelp, shells, driftwood, barnacles, dune grass), distant stacks and the surf's voice.
// No collision; the ground is the field's and the walls are ATidalCoast's.
UCLASS(NotPlaceable)
class HORSEGAME_API ATidalCoastWater : public AActor
{
    GENERATED_BODY()
public:
    ATidalCoastWater();
    // The ground once; the tide whenever the step changes.
    void Build(const coast::Ground& Ground);
    void Show(const coast::Ground& Ground, int32 Step);
    virtual void Tick(float DeltaSeconds) override;

    // What this actor last showed, for the probe.
    int32 ShownStep() const { return LastStep; }
    double ShownLevel() const { return LastLevel; }
    int32 SurfCount() const { return SurfTotal; }
    int32 ItemCount() const { return ItemTotal; }

private:
    void Kit(const coast::Ground& Ground, int32 Step);

    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Water;
    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Dressing;
    UPROPERTY()
    TObjectPtr<UInstancedStaticMeshComponent> Breakers;
    UPROPERTY()
    TObjectPtr<UAudioComponent> Voice;

    int32 LastStep = -1;
    double LastLevel = -1e9;
    double LastHigh = -1e9, LastLow = 1e9;
    int32 SurfTotal = 0;
    int32 ItemTotal = 0;
    float Clock = 0;
    struct FSurfMark
    {
        FVector At;
        FVector Dir;
        float Size = 1;
        float Phase = 0;
        uint8 Kind = 0;
    };
    TArray<FSurfMark> Surf;
};

// Opt-in: -PastureFeatures=GenerationField,TidalCoast (add PlanetGround for planet ground and tides,
// Weather for the surf's voice) on the server and every client, with -FieldPatches=4x4 or larger.
// Enable it instead of Watercourse or StreamFord, not with them: all three reshape the whole field.
UCLASS()
class HORSEGAME_API UTidalCoastFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
    virtual void OnWorldBeginPlay(UWorld& World) override;

    // Called by the definition actor on each peer.
    void SetRequest(const TidalCoastArt::FRequest& InRequest);
    void ServerGroundArrived(uint64 Digest);
    void ClockArrived(const FTidalCoastClock& Clock);
    // Server only: the clock moved on.
    void AdvanceTo(int32 Step);

    // The carved coast on this peer, or null before the field builds with it or if refused.
    const coast::Ground* GetCoast() const { return Built.get(); }
    bool IsReady() const { return Built != nullptr && bApplied; }
    int32 GetStep() const { return Step; }
    double GetLevel() const { return IsReady() ? Built->tide().level(Step) : 0; }
    bool IsClosed() const { return IsReady() && Built->closedAt(Step); }
    uint64 GetGroundDigest() const { return LocalGroundDigest; }
    uint64 GetTideDigest() const { return LocalTideDigest; }
    // False only on a client whose ground or tide differs from the server's at the same step.
    bool DigestsMatch() const;
    // Water at a world position now; dry before the coast exists.
    stream::Water WaterAt(const FVector& World) const;
    // Read-only query for marsh plants, mangroves and reefs (#39): tide level and phase, depth,
    // salinity proxy, exposure fraction and wave energy at a world position now.
    coast::Reading ReadingAt(const FVector& World) const { return IsReady() ? Built->readingAt(World.X, World.Y, Step) : coast::Reading{}; }
    const ATidalCoastWater* GetWaterActor() const { return WaterActor; }

private:
    bool Fill(genfield::Field& Next);
    void Applied(AGenerationField& Field);
    void ShowStep(int32 InStep);

    FGenerationFieldSource Previous;
    TidalCoastArt::FRequest Request;
    bool bHasRequest = false;
    bool bServer = false;
    int32 LastLoggedClosed = -1;
    int32 ResolvedAt = -1;
    bool bApplied = false;
    bool bRefusedLogged = false;
    bool bApplyQueued = false;
    bool bExclusive = true;
    uint64 LocalGroundDigest = 0;
    uint64 ServerGroundDigest = 0;
    uint64 LocalTideDigest = 0;
    FTidalCoastClock ServerClock;
    bool bHasClock = false;
    int32 Step = 0;
    std::shared_ptr<const coast::Ground> Built;
    const genfield::Ground* BuiltOn = nullptr;
    TArray<double> BuiltLayout;
    uint64 BuiltSeed = 0;
    FIntPoint BuiltPatches = FIntPoint::ZeroValue;

    UPROPERTY()
    TObjectPtr<ATidalCoastWater> WaterActor;
    UPROPERTY()
    TObjectPtr<ATidalCoast> Definition;
};
