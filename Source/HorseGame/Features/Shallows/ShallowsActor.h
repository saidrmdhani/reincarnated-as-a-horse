#pragma once

#include "CoreMinimal.h"
#include "Features/Shallows/Shallows.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "Tasks/Task.h"
#include "ShallowsActor.generated.h"

class UCapsuleComponent;
class UProceduralMeshComponent;

// The Unreal side of Shallows. Shallows.h owns the rules; see Tools/Shallows/README.md.
namespace ShallowsArt
{
// What the server reads: -ShallowsSeed=N (0: the field's seed) -ShallowsWarmth=W (0 cold to 1 hot;
// default: the planet cell's temperature, or the authored warm temperate 0.6) -ShallowsUninhabited
// (a seed with no life) -ShallowsBarren=X,Y[;X,Y...] (patches with nothing living).
struct FRequest
{
    uint32 Seed = 0;
    float Warmth = -1;
    bool bUninhabited = false;
    TArray<FIntPoint> Barren;
};
HORSEGAME_API FRequest FromCommandLine(const TCHAR* CommandLine);

// The settings every peer derives from the replicated request, the field's seed and, on planet
// ground, the planet cell under the coast (its temperature and whether the seed has life at all).
HORSEGAME_API shallows::Settings SettingsFor(const FRequest& Request, uint64 FieldSeed, const coast::Ground& Coast, const UWorld* World);

// Every peer names a trunk's collider the same, so a horse standing against it resolves on clients.
HORSEGAME_API FName TrunkName(uint64 Id);
} // namespace ShallowsArt

// The server's plan, for clients to compare with their own.
USTRUCT()
struct FShallowsPlanned
{
    GENERATED_BODY()
    UPROPERTY()
    uint64 Digest = 0;
    UPROPERTY()
    int32 Colonies = 0;
    UPROPERTY()
    int32 Trunks = 0;
};

// The request (once) and the server's plan digest. Every peer plans the same colonies from the
// coast and these values, so no colony crosses the network. Every peer, the dedicated server
// included, also builds the palm and mangrove trunks here as named, net-addressable static capsules.
UCLASS(NotPlaceable)
class HORSEGAME_API AShallows : public AActor
{
    GENERATED_BODY()
public:
    AShallows();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    static AShallows* Find(const UWorld* World);

    // Server only, before FinishSpawning.
    void Configure(const ShallowsArt::FRequest& Request);
    void Publish(const FShallowsPlanned& Planned);

    ShallowsArt::FRequest GetRequest() const;
    bool HasRequest() const { return bHasRequest; }
    const FShallowsPlanned& GetServerPlanned() const { return ServerPlanned; }

    void BuildTrunks(const std::vector<shallows::PatchPlan>& Plans);
    void ClearTrunks();
    int32 TrunkCount() const { return Trunks.Num(); }
    bool IsTrunk(const UPrimitiveComponent* Component) const;

private:
    UPROPERTY(ReplicatedUsing = OnRep_Request)
    uint32 Seed = 0;
    UPROPERTY(ReplicatedUsing = OnRep_Request)
    float Warmth = -1;
    UPROPERTY(ReplicatedUsing = OnRep_Request)
    bool bUninhabited = false;
    UPROPERTY(ReplicatedUsing = OnRep_Request)
    TArray<FIntPoint> Barren;
    UPROPERTY(ReplicatedUsing = OnRep_Planned)
    FShallowsPlanned ServerPlanned;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UCapsuleComponent>> Trunks;

    UFUNCTION()
    void OnRep_Request();
    UFUNCTION()
    void OnRep_Planned();

    bool bHasRequest = false;
};

// Client-local colonies: one mesh per patch, full detail in the near ring round the camera and
// silhouettes beyond it, floating leaves moved with the water each tide step. No collision.
UCLASS(NotPlaceable)
class HORSEGAME_API AShallowsKit : public AActor
{
    GENERATED_BODY()
public:
    AShallowsKit();
    virtual void Tick(float DeltaSeconds) override;

    void Build(std::shared_ptr<const coast::Ground> Coast, std::shared_ptr<const std::vector<shallows::PatchPlan>> Plans);
    // Moves floating colonies to the water at this tide step.
    void Show(int32 Step);
    // Re-evaluates the near ring from this viewpoint now.
    void View(const FVector& From);

    // What the kit shows, for the probe.
    TArray<uint64> ShownIds(int32 Px, int32 Py) const;
    bool IsNear(int32 Px, int32 Py) const;
    int32 RebuildCount() const { return Rebuilds; }
    int32 ShownStep() const { return LastStep; }
    // Where each shown floating colony is drawn now, by id.
    const TMap<uint64, double>& FloatingZ() const { return FloatZ; }
    int32 TriangleCount() const;

private:
    struct FPatch
    {
        UProceduralMeshComponent* Mesh = nullptr; // Held by Meshes.
        shallows::Detail Detail = shallows::Detail::Far;
        TArray<uint64> Ids;
        TArray<int32> Floating; // Indices into the patch's plan.
        int32 Triangles = 0;
        int32 FloatTriangles = 0;
    };
    void Rebuild(int32 Px, int32 Py);
    void Float(int32 Px, int32 Py);
    const shallows::PatchPlan* PlanOf(int32 Px, int32 Py) const;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UProceduralMeshComponent>> Meshes;

    std::shared_ptr<const coast::Ground> Coast;
    std::shared_ptr<const std::vector<shallows::PatchPlan>> Plans;
    std::unique_ptr<shallows::Ring> Ring;
    TArray<FPatch> Patches;
    TMap<uint64, double> FloatZ;
    int32 LastStep = -1;
    int32 Rebuilds = 0;
};

// Opt-in: -PastureFeatures=GenerationField,TidalCoast,Shallows on the server and every client, with
// -FieldPatches=4x4 or larger. Add PlanetGround for the planet's climate and life.
UCLASS()
class HORSEGAME_API UShallowsFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void OnWorldBeginPlay(UWorld& World) override;

    // Every peer, from AShallows::Tick: starts a plan when the coast or the request changes,
    // applies a finished one and follows the tide.
    void Pump(AShallows& Definition);
    void PlannedArrived(const FShallowsPlanned& Planned);

    bool IsReady() const { return Plans != nullptr; }
    const std::vector<shallows::PatchPlan>* GetPlans() const { return Plans.get(); }
    const coast::Ground* GetCoast() const { return PlannedOn.get(); }
    const shallows::Settings& GetSettings() const { return Settings; }
    uint64 GetDigest() const { return Digest; }
    const shallows::Census& GetCensus() const { return Counts; }
    // False only on a client whose plan differs from the server's.
    bool DigestsMatch() const;
    const AShallowsKit* GetKit() const { return Kit; }
    AShallowsKit* GetKit() { return Kit; }

private:
    void Apply(AShallows& Definition, std::vector<shallows::PatchPlan>&& Result);
    const shallows::Settings& SettingsNow(const AShallows& Definition, const std::shared_ptr<const coast::Ground>& Coast, uint64 FieldSeed);

    bool bServer = false;
    bool bEnabled = true;
    bool bRefusedLogged = false;
    FShallowsPlanned ServerPlanned;
    shallows::Settings Settings;
    uint64 SettingsKey = 0;
    // The settings for the coast and planet as they are now, worked out once per change.
    shallows::Settings Current;
    const coast::Ground* CurrentFor = nullptr;
    const void* CurrentPlanet = nullptr;
    uint64 Digest = 0;
    shallows::Census Counts;
    std::shared_ptr<const coast::Ground> PlannedOn;
    std::shared_ptr<const std::vector<shallows::PatchPlan>> Plans;

    struct FPending
    {
        std::shared_ptr<const coast::Ground> Coast;
        shallows::Settings Settings;
        uint64 Key = 0;
        UE::Tasks::TTask<std::vector<shallows::PatchPlan>> Task;
    };
    TOptional<FPending> Pending;

    UPROPERTY()
    TObjectPtr<AShallowsKit> Kit;
    UPROPERTY()
    TObjectPtr<AShallows> Definition;
};
