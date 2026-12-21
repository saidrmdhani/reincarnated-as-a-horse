#pragma once

#include "CoreMinimal.h"
#include "Features/GroundStreaming/Course.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "GroundStreamingActor.generated.h"

class UBoxComponent;
class UPrimitiveComponent;
class UInstancedStaticMeshComponent;
class UMaterialInterface;
class UProceduralMeshComponent;

// Settings read from the command line. See Tools/GroundStreaming/README.md.
struct FGroundStreamingOptions
{
    uint32 Seed = 73;             // -GroundSeed=73, server only; replicated.
    int32 DetailBias = 0;         // -GroundDetail=0..2, this client's own choice.
    int32 ApplyPerFrame = 1;      // -GroundApplyPerFrame=1
    float SlowLoad = 0;           // -GroundSlowLoad=0.6: seconds added to every build, to force stalls.
    bool bTestEdit = false;       // -GroundTestEdit: the server removes the course's test boulder.
    float ReseedAfter = 0;        // -GroundReseedAfter=30: the server moves to Seed + 1 once, after this many seconds.
    float ApplyBudgetMs = 8;      // -GroundApplyBudgetMs=8: the most one frame's tile applies may take, after warm-up.
    FString EditsFile;            // -GroundEditsFile=path: the server's saved edits; default Saved/GroundStreaming-edits-SEED.txt.
    bool bNoSave = false;         // -GroundNoSave: the server neither loads nor saves edits.
    int32 PoolLimit = 96;         // -GroundPoolLimit=96: tile component sets kept for reuse before retired ones go.

    static FGroundStreamingOptions FromCommandLine(const TCHAR* CommandLine);
};

// Another feature's ground, streamed by this actor instead of the course (GlobeEntry). Register it
// with UGroundStreamingFeature::SetSource on every peer from that feature's Initialize.
struct FGroundStreamingSource
{
    // Fills the field to stream on this peer. False while this peer is not ready (still
    // simulating, say); the actor asks again every frame. Game thread.
    TFunction<bool(genfield::Field& Out)> Field;
    // Adjusts this peer's settings, after the course's server or client defaults.
    TFunction<void(streaming::Config& Config)> Tune;
    // Positions to keep streamed besides the horses, such as starts no horse has reached yet.
    TFunction<void(std::vector<streaming::Rider>& Riders)> Anchors;
    // Game-thread notifications for source-owned tile dressing. Apply may repeat when a tile is
    // rebuilt; consumers must make it idempotent. Retirement also cancels pending tile work.
    TFunction<void(streaming::TileKey, const genfield::Field&)> ApplyTile;
    TFunction<void(streaming::TileKey)> RetireTile;
    TFunction<bool()> SuppressBoulders; // The source supplies its own coordinated solid dressing.

    bool IsSet() const { return static_cast<bool>(Field); }
};

namespace GroundStreamingMesh
{
// World-space flat-shaded triangles to one mesh section, with Pine Valley Paint colours.
HORSEGAME_API void ToSection(const std::vector<genfield::Vertex>& Source, TArray<FVector>& Vertices, TArray<int32>& Triangles,
                             TArray<FVector>& Normals, TArray<FColor>& Colours);
} // namespace GroundStreamingMesh

USTRUCT()
struct FGroundStreamingEdit
{
    GENERATED_BODY()

    UPROPERTY()
    FIntPoint Tile = FIntPoint::ZeroValue;

    UPROPERTY()
    uint64 Id = 0;
};

// One tile's components. Each tile key gets its own set, named after the key and net-addressable,
// so a horse standing on a tile replicates it as its movement base. The course has 30 tiles, so
// sets are kept for the session: a retired tile's set is cleared and reused when the tile returns.
USTRUCT()
struct FGroundStreamingTile
{
    GENERATED_BODY()

    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Collision = nullptr; // Full lattice, hidden, blocks everything.

    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Visual = nullptr;    // This client's level of detail, no collision.

    UPROPERTY()
    TObjectPtr<UInstancedStaticMeshComponent> Boulders = nullptr;

    uint64 Surface = 0; // streaming::TileBuild::surface of the cooked collision, 0 when cleared.
    bool bLive = false; // Holds an applied build.
};

// Streams the course's ground around every horse. The server replicates only the seed and the
// removed boulders; each peer runs its own streaming::Streamer, builds tiles on background tasks
// and applies at most ApplyPerFrame of them per frame. A tile's collision is replaced in the same
// frame its new build is applied, and missing tiles next to a horse are filled with invisible
// blockers, so a horse always has ground under it.
UCLASS()
class HORSEGAME_API AGroundStreaming : public AActor
{
    GENERATED_BODY()
public:
    AGroundStreaming();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    static AGroundStreaming* Find(const UWorld* World);

    // Server only, before BeginPlay.
    void Configure(const FGroundStreamingOptions& Options);

    // Server only: removes a boulder for every peer, including late joiners.
    void RemoveBoulder(streaming::TileKey Tile, uint64 Id);

    // Null until BeginPlay.
    const streaming::Streamer* Streamer() const { return Stream.Get(); }
    // Z of the full-lattice collision under a world position.
    double SurfaceZ(const FVector& World) const;
    // True off the course or on a tile whose collision is applied.
    bool HasGroundAt(const FVector& World) const { return !Stream || Stream->canStand(World.X, World.Y); }
    // True for this actor's tile collision, boulders and blockers.
    bool Owns(const UPrimitiveComponent* Component) const;

    // Slowest frame of tile applies since warm-up, in ms, and this peer's budget for it.
    double PeakApplyMs() const { return PeakApply; }
    float ApplyBudgetMs() const { return Options.ApplyBudgetMs; }
    // Client only: jumps of the local horse over 50 cm that its velocity does not explain, after
    // warm-up. Server corrections show up here; a session where blockers or footing disagree
    // between server and client would count them.
    int32 Snaps() const { return SnapCount; }

private:
    UPROPERTY(ReplicatedUsing = OnRep_Seed)
    uint32 Seed = 73;

    UPROPERTY(ReplicatedUsing = OnRep_Edits)
    TArray<FGroundStreamingEdit> Edits;

    UPROPERTY()
    TMap<FIntPoint, FGroundStreamingTile> Tiles;

    UPROPERTY()
    TArray<TObjectPtr<UBoxComponent>> Blockers;

    TArray<FIntPoint> BlockerTiles; // The tile each active blocker covers, in Blockers order.

    UPROPERTY()
    TObjectPtr<UMaterialInterface> Paint = nullptr;

    UPROPERTY()
    TObjectPtr<UMaterialInterface> Stone = nullptr;

    UFUNCTION()
    void OnRep_Seed();

    UFUNCTION()
    void OnRep_Edits();

    // Creates the streamer once its field exists: at once for the course, or when the source is
    // ready. False while waiting.
    bool StartStream();
    void ApplyReplicatedEdits();
    // Server only. The edit file for the current seed, or empty when saving is off.
    FString EditsPath() const;
    void LoadSavedEdits();
    void SaveEdits() const;
    void Launch(streaming::Job Job);
    void Place(const streaming::Apply& Apply);
    void Release(streaming::TileKey Key);
    FGroundStreamingTile& Acquire(streaming::TileKey Key);
    void UpdateBlockers(const std::vector<streaming::Rider>& Riders);
    void Report();
    void CountSnaps(const UWorld& World, float DeltaSeconds);

    // Finished builds, filled by background tasks and drained on the game thread once NotBefore
    // has passed (the forced slow load). std::vector, not TArray: a TileBuild holds std::strings,
    // which TArray's memmove relocation would corrupt.
    struct FFinished
    {
        streaming::TileBuild Build;
        double NotBefore = 0;
    };
    struct FMailbox
    {
        FCriticalSection Lock;
        std::vector<FFinished> Done;
    };
    TSharedPtr<FMailbox, ESPMode::ThreadSafe> Mailbox;
    TUniquePtr<streaming::Streamer> Stream;
    FGroundStreamingOptions Options;
    double NextReport = 0;
    double WorstApplyMs = 0; // Since the last report.
    double PeakApply = 0;    // Since warm-up, never reset.
    int32 SnapCount = 0;
    FVector LastLocal = FVector::ZeroVector;
    FVector LastLocalVelocity = FVector::ZeroVector;
    bool bHaveLocal = false;
    int32 ActiveBlockers = 0;
    bool bReseeded = false;
    bool bEdited = false;
    // Set when another feature supplies the ground: no course edit, no reseed.
    FGroundStreamingSource Source;
    bool bSourced = false;
    bool bStartFailed = false;
};

// Opt-in: -PastureFeatures=GroundStreaming on the server and every client.
UCLASS()
class HORSEGAME_API UGroundStreamingFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;

    // Lets one other slice stream its own ground instead of the course. Call it from that slice's
    // Initialize, after Collection.InitializeDependency<UGroundStreamingFeature>(), on every peer.
    void SetSource(FGroundStreamingSource InSource) { Source = MoveTemp(InSource); }
    const FGroundStreamingSource& GetSource() const { return Source; }

private:
    FGroundStreamingSource Source;
};
