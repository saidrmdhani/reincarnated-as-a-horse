#pragma once

#include "CoreMinimal.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/Strata/StrataCover.h"
#include "Features/Strata/CoreExposure.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "StrataActor.generated.h"

class UInstancedStaticMeshComponent;
class UProceduralMeshComponent;
class UShapeComponent;

// The Unreal side of Strata. Strata.h and StrataCover.h own the numbers; see Tools/Strata/README.md.
namespace StrataArt
{
// What the server reads: -StrataRock=Granite|Sandstone|Limestone|Shale|Shingle (default: the
// planet's, or Sandstone on the test field), -StrataSeed=N (salt for local features),
// -StrataFault (the probe's single scarp on the test field) and -StrataThrow=cm (10–250, default 90).
struct FRequest
{
    uint8 Rock = 255; // 255: from the history.
    uint32 Salt = 0;
    bool bFault = false;
    float Throw = 90;
};
HORSEGAME_API FRequest FromCommandLine(const TCHAR* CommandLine);

// The history every peer derives: from the planet under the arena framing when the field rests on
// planet ground (Snap non-null), otherwise authored for the test field from the field's seed.
HORSEGAME_API strata::History HistoryFor(const genfield::Field& Field, const FRequest& Request, const planetground::Snapshot* Snap,
                                         int32 Face, double PlanetX, double PlanetY);
HORSEGAME_API strata::Design DesignFor(const strata::History& History, const genfield::Layout& Layout, const FRequest& Request);

// Collision for an outcrop: a box standing on its base, turned by its yaw. Returns the box centre;
// OutExtent gets its half extents.
HORSEGAME_API FTransform OutcropCollision(const strata::Outcrop& Outcrop, FVector& OutExtent);
// The visual transform of an outcrop's RockCover mesh: scaled to the box, tilted by the dip.
HORSEGAME_API FTransform OutcropVisual(const strata::Outcrop& Outcrop);
// The rocks::Stone that names a piece's RockCover mesh: its shape with the strata look.
HORSEGAME_API rocks::Stone MeshStone(rocks::Shape Shape, const strata::Look& Look);
// Distant silhouette: ring triangles (flat-shaded, Paint colours) around a fixture, from the
// unframed strata ground. No collision.
HORSEGAME_API void RingSection(const strata::Ground& Ground, const genfield::Field& Field, TArray<FVector>& Vertices, TArray<int32>& Triangles,
                               TArray<FVector>& Normals, TArray<FColor>& Colours);
} // namespace StrataArt

// The server's request, replicated once, and its digest of the strata it built. Every peer wraps the
// same ground with the same history and builds the same outcrops and stones from it, so only these
// numbers cross the network. Solid stones are named from their stable ids and net-addressable, so a
// horse standing on one resolves the same base on every peer. A client whose digest differs logs it.
UCLASS(NotPlaceable)
class HORSEGAME_API AStrataSite : public AActor
{
    GENERATED_BODY()
public:
    AStrataSite();
    virtual void BeginPlay() override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    static AStrataSite* Find(const UWorld* World);

    // Server only, before BeginPlay.
    void Configure(const StrataArt::FRequest& Request);
    void SetServerDigest(uint64 Digest) { ServerDigest = Digest; }
    uint64 GetServerDigest() const { return ServerDigest; }
    uint64 GetServerCoverDigest() const { return ServerCoverDigest; }

    // Builds this peer's outcrops, stones and distant ring on the field's strata ground.
    void BuildCover(const genfield::Field& Field, const strata::Ground& Ground);
    bool IsCovered() const { return bCovered; }
    uint64 SolidDigest() const { return CoverDigest; }
    // True on the server, and on a client whose outcrops and solid stones match the server's.
    bool CoverMatches() const { return HasAuthority() || (bCovered && ServerCoverDigest != 0 && CoverDigest == ServerCoverDigest); }
    int32 SolidCount() const { return Solids.Num(); }

private:
    UPROPERTY(ReplicatedUsing = OnRep_Request)
    uint8 Rock = 255;
    UPROPERTY(ReplicatedUsing = OnRep_Request)
    uint32 Salt = 0;
    UPROPERTY(ReplicatedUsing = OnRep_Request)
    bool bFault = false;
    UPROPERTY(ReplicatedUsing = OnRep_Request)
    float Throw = 90;
    UPROPERTY(ReplicatedUsing = OnRep_Digest)
    uint64 ServerDigest = 0;
    UPROPERTY(ReplicatedUsing = OnRep_CoverDigest)
    uint64 ServerCoverDigest = 0;

    UPROPERTY()
    TArray<TObjectPtr<UShapeComponent>> Solids;
    UPROPERTY()
    TArray<TObjectPtr<UInstancedStaticMeshComponent>> Batches;
    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Skyline;

    bool bCovered = false;
    uint64 CoverDigest = 0;

    UFUNCTION()
    void OnRep_Request();
    UFUNCTION()
    void OnRep_Digest();
    UFUNCTION()
    void OnRep_CoverDigest();
    void CompareCover() const;
    void Hand();
};

// Opt-in: -PastureFeatures=GenerationField,Strata (add PlanetGround for planet history) on the server
// and every client. Strata wraps whatever ground the field already has: it starts PlanetGround and StreamFord first when they are listed, so it is always the outermost ground.
UCLASS()
class HORSEGAME_API UStrataFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
    virtual void OnWorldBeginPlay(UWorld& World) override;

    void SetRequest(const StrataArt::FRequest& InRequest);
    void ServerDigestArrived(uint64 Digest);

    // The strata ground on this peer, or null before the field builds with it. The read-only query
    // for other slices (Watercourse, #35): GetGround()->at(X, Y) gives landform, rock, dip, strike,
    // exposure and substrate at a field position.
    const strata::Ground* GetGround() const { return bApplied ? Built.get() : nullptr; }
    bool IsReady() const { return GetGround() != nullptr; }
    bool DigestMatches() const { return bServer || (ServerDigest != 0 && LocalDigest == ServerDigest); }
    uint64 GetLocalDigest() const { return LocalDigest; }
    // What strata says under a world position; a default Point before the ground exists.
    strata::Point SampleAt(const FVector& World) const;
    // Only planet-backed fields have a core. Depth is metres below the local surface.
    // Rebuilds use the same immutable snapshot as the surrounding field.
    bool SampleCoreAt(const FVector& World, double DepthMetres, bool bCutFace, strata::core::Sample& Out) const;

private:
    bool Fill(genfield::Field& Next);
    void Applied(AGenerationField& Field);
    void Compare();

    FGenerationFieldSource Previous;
    StrataArt::FRequest Request;
    bool bHasRequest = false;
    bool bServer = false;
    bool bApplied = false;
    bool bApplyQueued = false;
    uint64 LocalDigest = 0;
    uint64 ServerDigest = 0;
    std::shared_ptr<const strata::Ground> Built;
    planetground::Snapshot CoreSnapshot;
    int32 CoreFace = 0;
    const genfield::Ground* BuiltOn = nullptr;
    TArray<double> BuiltLayout;
    uint64 BuiltSeed = 0;
    FIntPoint BuiltPatches = FIntPoint::ZeroValue;

    UPROPERTY()
    TObjectPtr<AStrataSite> Site;
};
