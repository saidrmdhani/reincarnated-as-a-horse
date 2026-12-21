#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/Upheaval/Upheaval.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "UpheavalActor.generated.h"

class AHorseRunner;
class UBoxComponent;
class UInstancedStaticMeshComponent;
class UProceduralMeshComponent;
class UWatercourseFeature;

// The Unreal side of upheaval. Upheaval.h owns the numbers; see Tools/Upheaval/README.md.
namespace UpheavalArt
{
// What the server reads: -UpheavalScript=Showcase|Drill|Planet|None, -UpheavalRate=S (seconds per step,
// 0 holds the clock), -UpheavalStart=N (the first event's step), -UpheavalPersist (keep and reload the
// journal in Saved/Upheaval/).
struct FRequest
{
    FString Script = TEXT("Showcase");
    float Rate = 1;
    int32 Start = 4;
    bool bPersist = false;
};
HORSEGAME_API FRequest FromCommandLine(const TCHAR* CommandLine);

// Matte diorama colours in Pine Valley's Paint encoding. Lava cools from glowing orange to crust to basalt.
HORSEGAME_API FColor ColourOf(upheaval::Material Material, double Cooling, double Shade);
HORSEGAME_API FLinearColor BurstColour(upheaval::Burst::Kind Kind);

// A prop's low-poly triangles, flat shaded, in world space.
HORSEGAME_API void AddProp(const upheaval::Prop& Prop, FColor Colour, TArray<FVector>& Vertices, TArray<int32>& Triangles, TArray<FVector>& Normals,
                           TArray<FColor>& Colours);
// A solid prop's collision box.
HORSEGAME_API FTransform SolidTransform(const upheaval::Prop& Prop, FVector& OutExtent);

// The journal file for this server.
HORSEGAME_API FString JournalPath(const FString& Script, const genfield::Field& Field);
} // namespace UpheavalArt

// One event of the server's log, as it replicates. Upheaval.h's Event in UPROPERTY form.
USTRUCT()
struct FUpheavalEventEntry
{
    GENERATED_BODY()
    UPROPERTY()
    uint8 Kind = 0;
    UPROPERTY()
    int32 Step = 0;
    UPROPERTY()
    int32 Cue = 0;
    UPROPERTY()
    int32 X = 0;
    UPROPERTY()
    int32 Y = 0;
    UPROPERTY()
    int32 Heading = 0;
    UPROPERTY()
    int32 Size = 0;
    UPROPERTY()
    int32 Magnitude = 0;
    UPROPERTY()
    int32 Flags = 0;
    UPROPERTY()
    uint32 Salt = 0;

    static FUpheavalEventEntry From(const upheaval::Event& E);
    upheaval::Event ToEvent() const;
};

// The server's clock and what it built: the step, how many events it has applied, the checksum of its
// field and the digest of its props (solids included) with them, and the digest of the whole log. Planned turns true once the server has written its
// script into the log, so clients build nothing before that.
USTRUCT()
struct FUpheavalClock
{
    GENERATED_BODY()
    UPROPERTY()
    int32 Step = 0;
    UPROPERTY()
    int32 Applied = -1;
    UPROPERTY()
    uint64 FieldChecksum = 0;
    UPROPERTY()
    uint64 LogDigest = 0;
    UPROPERTY()
    uint64 PropDigest = 0;
    UPROPERTY()
    bool bPlanned = false;
};

// The ordered event log and the clock, replicated to every peer. Every peer builds the same terrain
// from them; only these numbers cross the network. Every peer, the dedicated server included, also
// builds the solid props (basalt columns, lava blocks, boulders, buried trunks) here as named,
// net-addressable static boxes.
UCLASS(NotPlaceable)
class HORSEGAME_API AUpheavalLog : public AActor
{
    GENERATED_BODY()
public:
    AUpheavalLog();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    static AUpheavalLog* Find(const UWorld* World);

    // Server only.
    void Configure(const UpheavalArt::FRequest& Request);
    // Appends or refuses (returns why) an event to the server's log, checked against the field layout it
    // will land on (the field being planned may not be built yet).
    FString Append(const upheaval::Event& Event, const genfield::Layout& Layout);
    void MarkPlanned() { Clock.bPlanned = true; Clock.LogDigest = upheaval::digest(GetLog()); }
    void Publish(int32 Applied, uint64 Checksum, uint64 Props);
    void Restore(const upheaval::Log& Loaded, int32 Step);

    upheaval::Log GetLog() const;
    const FUpheavalClock& GetClock() const { return Clock; }
    float GetRate() const { return Rate; }
    const UpheavalArt::FRequest& GetRequest() const { return Request; }

    void BuildSolids(const upheaval::Terrain& Terrain);
    int32 SolidCount() const { return Solids.Num(); }
    bool IsSolid(const UPrimitiveComponent* Component) const;

private:
    UPROPERTY(ReplicatedUsing = OnRep_Log)
    TArray<FUpheavalEventEntry> Events;
    UPROPERTY(ReplicatedUsing = OnRep_Clock)
    FUpheavalClock Clock;
    UPROPERTY(Replicated)
    float Rate = 1;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UBoxComponent>> Solids;

    UFUNCTION()
    void OnRep_Log();
    UFUNCTION()
    void OnRep_Clock();
    void Hand();

    UpheavalArt::FRequest Request;
    float Carry = 0;
};

// Per horse: the server takes a horse out of an event's way, or out of somewhere it cannot ride out
// of, to a reachable refuge. A rider may also ask (console Upheaval.Rescue); the server refuses when
// the horse can ride out on its own.
UCLASS()
class HORSEGAME_API UUpheavalRescue : public UActorComponent
{
    GENERATED_BODY()
public:
    UUpheavalRescue();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    UFUNCTION(Server, Reliable)
    void ServerRequestRescue();
    UFUNCTION(Client, Reliable)
    void ClientRescued(FVector Location, int32 Event);
    UFUNCTION(Client, Reliable)
    void ClientRescueRefused(const FString& Why);

    // Server: move the horse to a refuge.
    void Rescue(const FVector& Location, int32 Event);

    int32 GetRescues() const { return Rescues; }
    int32 GetRefusals() const { return Refusals; }
    const FString& GetLastRefusal() const { return LastRefusal; }
    FVector GetLastRefuge() const { return LastRefuge; }
    int32 GetLastEvent() const { return LastEvent; }

private:
    UPROPERTY(Replicated)
    int32 Rescues = 0;
    UPROPERTY(Replicated)
    FVector LastRefuge = FVector::ZeroVector;
    UPROPERTY(Replicated)
    int32 LastEvent = -1;
    int32 Refusals = 0;
    FString LastRefusal;
    double LastRequest = -1e9;
};

// Client-local visuals: the material skin over changed ground, props, ponds and spill water, approach
// cues, active bursts and ongoing plumes. No collision; the ground is the field's and the solids are
// AUpheavalLog's.
UCLASS(NotPlaceable)
class HORSEGAME_API AUpheavalArt : public AActor
{
    GENERATED_BODY()
public:
    AUpheavalArt();
    virtual void Tick(float DeltaSeconds) override;

    // The terrain once per applied change; the step whenever the clock moves.
    void Build(std::shared_ptr<const upheaval::Terrain> Terrain, const genfield::Field& Field, int32 Step);
    void SetStep(int32 Step, const upheaval::Log& Log);
    void Play(const std::vector<upheaval::Burst>& Bursts);

    int32 LiveBursts() const { return Live.Num(); }

private:
    void Skin(int32 Step);

    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Ground;
    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Props;
    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Water;
    UPROPERTY()
    TArray<TObjectPtr<UInstancedStaticMeshComponent>> Puffs;

    struct FLive
    {
        upheaval::Burst Burst;
        float Age = 0;
        bool bLoop = false;
    };
    TArray<FLive> Live;
    std::vector<upheaval::Burst> Looping;
    std::shared_ptr<const upheaval::Terrain> Shown;
    genfield::Field FieldShown;
    uint64 SkinKey = ~0ull;
    float Clock = 0;
    bool bPuffsLoaded = false;
};

// Opt-in: -PastureFeatures=GenerationField,Upheaval on the server and every client (add Watercourse with
// -FieldPatches=4x4 for the island and the closed reach, PlanetGround for the planet's rock, snow and
// history). Upheaval wraps whatever ground the field has, last.
UCLASS()
class HORSEGAME_API UUpheavalFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void HorseReady(AHorseRunner& Horse) override;

    // Called by the log actor on each peer.
    void LogArrived(const upheaval::Log& InLog, const FUpheavalClock& InClock);
    // Server: the clock moved on.
    void StepTo(int32 Step);

    // Server: a rider asked for a rescue. Empty when it was given, otherwise why not.
    FString RequestRescue(AHorseRunner& Horse);

    bool IsReady() const { return Built != nullptr && bApplied; }
    const upheaval::Terrain* GetTerrain() const { return Built.get(); }
    std::shared_ptr<const upheaval::Terrain> GetTerrainShared() const { return Built; }
    const upheaval::Log& GetLog() const { return History; }
    int32 GetStep() const { return Step; }
    int32 GetApplied() const { return AppliedCount; }
    uint64 GetFieldChecksum() const { return LocalChecksum; }
    uint64 GetPropDigest() const { return LocalProps; }
    // Events whose approach cue is showing now.
    bool CueShowing(int32 Event) const;
    // Active effects this peer saw land (zero on a cold join until something new lands).
    int32 GetWitnessedBursts() const { return WitnessedBursts; }
    int32 GetWitnessedEvents() const { return WitnessedEvents; }
    // False on a client whose field differs from the server's with the same events applied.
    bool DigestsMatch() const;
    const UWatercourseFeature* GetWatercourse() const { return Water; }
    const upheaval::Travel& GetTravel() const { return Travel; }

private:
    bool Fill(genfield::Field& Next);
    void QueueApply();
    void Applied(AGenerationField& Field);
    void Plan(const genfield::Field& Next, const course::Ground* Network);
    void RescueFresh(const std::vector<int>& Fresh);
    upheaval::Site SiteFor(const genfield::Field& Next) const;
    void Save() const;

    FGenerationFieldSource Previous;
    UWatercourseFeature* Water = nullptr;
    bool bServer = false;
    bool bHasLog = false;
    bool bApplied = false;
    bool bApplyQueued = false;
    upheaval::Log History;
    FUpheavalClock ServerClock;
    int32 Step = 0;
    int32 AppliedCount = 0;
    uint64 LocalChecksum = 0;
    uint64 LocalProps = 0;
    std::shared_ptr<const upheaval::Terrain> Built;
    std::shared_ptr<const upheaval::Terrain> AppliedTerrain; // The last one the field applied.
    const genfield::Ground* BuiltOn = nullptr;
    int32 BuiltCount = -1;
    uint64 BuiltDigest = 0;
    TArray<double> BuiltLayout;
    FIntPoint BuiltPatches = FIntPoint::ZeroValue;
    genfield::Field BuiltField;
    upheaval::Witness Witness;
    int32 WitnessedBursts = 0;
    int32 WitnessedEvents = 0;
    upheaval::Travel Travel;
    FString JournalFile;

    UPROPERTY()
    TObjectPtr<AUpheavalLog> Definition;
    UPROPERTY()
    TObjectPtr<AUpheavalArt> Art;
};
