#pragma once

#include "CoreMinimal.h"
#include "Features/StreamFord/StreamFord.h"
#include "Features/GenerationField/GenerationField.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "StreamFordActor.generated.h"

class UInstancedStaticMeshComponent;
class UProceduralMeshComponent;

// The Unreal side of StreamFord. StreamFord.h owns the numbers; see Tools/StreamFord/README.md.
namespace StreamFordArt
{
// What the server reads: -StreamSeed=N (0: the field's seed) -StreamFordShift=cm -StreamClosed
// -StreamFlood=cm (0 to stream::kFloodMax).
struct FRequest
{
    uint32 Seed = 0;
    float FordShift = 0;
    bool bClosed = false;
    float Flood = 0;
};
HORSEGAME_API FRequest FromCommandLine(const TCHAR* CommandLine);

// The design every peer derives from the field and the request: authored on the test field, along
// the planet's drainage on planet ground (Planet non-null).
HORSEGAME_API stream::Design DesignFor(const genfield::Field& Field, const FRequest& Request, const stream::Drainage* Planet);

// One water mesh section from a sheet: positions, triangles, up normals and colours (depth tint in
// RGB, foam in alpha).
HORSEGAME_API void ToSection(const std::vector<stream::WaterVertex>& Sheet, TArray<FVector>& Vertices, TArray<int32>& Triangles,
                             TArray<FVector>& Normals, TArray<FColor>& Colours);
} // namespace StreamFordArt

// The stream's request, replicated once, and the server's digest of the water and ground it built.
// Every peer carves the same channel into the same field ground, so only these numbers cross the
// network. A client whose digest differs logs it and the probe fails.
UCLASS()
class HORSEGAME_API AStreamFordDefinition : public AActor
{
    GENERATED_BODY()
public:
    AStreamFordDefinition();
    virtual void BeginPlay() override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    // Server only, before BeginPlay.
    void Configure(const StreamFordArt::FRequest& Request);
    void SetServerDigest(uint64 Digest) { ServerDigest = Digest; }
    uint64 GetServerDigest() const { return ServerDigest; }

private:
    UPROPERTY(ReplicatedUsing = OnRep_Request)
    uint32 Seed = 0;
    UPROPERTY(ReplicatedUsing = OnRep_Request)
    float FordShift = 0;
    UPROPERTY(ReplicatedUsing = OnRep_Request)
    bool bClosed = false;
    UPROPERTY(ReplicatedUsing = OnRep_Request)
    float Flood = 0;
    // Set by the server once its field is built; replicates whenever it changes.
    UPROPERTY(ReplicatedUsing = OnRep_Digest)
    uint64 ServerDigest = 0;

    UFUNCTION()
    void OnRep_Request();
    UFUNCTION()
    void OnRep_Digest();
    void Hand();
};

// Client-local water: one translucent section per patch with Pine Valley's Stream material, and
// ripple rings at the hooves of horses wading. No collision; the ground is the field's.
UCLASS()
class HORSEGAME_API AStreamWater : public AActor
{
    GENERATED_BODY()
public:
    AStreamWater();
    void Build(std::shared_ptr<const stream::Ground> Ground, const genfield::Field& Field);
    void Clear();
    virtual void Tick(float DeltaSeconds) override;
    bool HasContinuousWaterAt(double Y) const;
    int32 ImpactCount(const AActor& Horse) const;

private:
    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Water;
    UPROPERTY()
    TObjectPtr<UInstancedStaticMeshComponent> Rings;

    struct FRing
    {
        FVector Location;
        FVector Current;
        float Age = 0;
    };
    TArray<FRing> Live;
    int32 NextRing = 0;
    struct FRiderImpact
    {
        float Time = 0;
        int32 Count = 0;
        bool bWading = false;
    };
    TMap<TWeakObjectPtr<const AActor>, FRiderImpact> Beat;
    std::shared_ptr<const stream::Ground> BuiltGround;
};

// Opt-in: -PastureFeatures=GenerationField,StreamFord (add PlanetGround to carve planet ground)
// on the server and every client, with -FieldPatches=3x2 or larger.
UCLASS()
class HORSEGAME_API UStreamFordFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
    virtual void OnWorldBeginPlay(UWorld& World) override;

    // Called by the definition actor on each peer once the request is known.
    void SetRequest(const StreamFordArt::FRequest& InRequest);
    void ServerDigestArrived(uint64 Digest);

    // The carved stream on this peer, or null before the field builds with it or if it was refused.
    const stream::Ground* GetStream() const { return Built.get(); }
    bool IsReady() const { return Built != nullptr && bApplied; }
    // False only on a client whose water or ground differs from the server's.
    bool DigestMatches() const { return !bDesynced && (bServer || (ServerDigest != 0 && LocalDigest == ServerDigest)); }
    // Depth, level and current of the stream at a world position; dry before the stream exists.
    stream::Water WaterAt(const FVector& World) const;

private:
    bool Fill(genfield::Field& Next);
    void Applied(AGenerationField& Field);
    void Compare();

    FGenerationFieldSource Previous;
    StreamFordArt::FRequest Request;
    bool bHasRequest = false;
    bool bServer = false;
    bool bApplied = false;
    bool bDesynced = false;
    bool bRefusedLogged = false;
    bool bApplyQueued = false;
    uint64 LocalDigest = 0;
    uint64 ServerDigest = 0;
    // The last carving and what it was carved into, so a refresh with the same input reuses it.
    std::shared_ptr<const stream::Ground> Built;
    const genfield::Ground* BuiltOn = nullptr;
    TArray<double> BuiltLayout;
    uint64 BuiltSeed = 0;
    FIntPoint BuiltPatches = FIntPoint::ZeroValue;

    UPROPERTY()
    TObjectPtr<AStreamWater> WaterActor;
    UPROPERTY()
    TObjectPtr<AStreamFordDefinition> Definition;
};
