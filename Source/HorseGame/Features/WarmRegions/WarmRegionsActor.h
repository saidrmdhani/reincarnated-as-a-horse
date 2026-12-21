#pragma once

#include "CoreMinimal.h"
#include "Features/WarmRegions/WarmRegions.h"
#include "Foundation/PastureFeature.h"
#include "Features/GenerationField/GenerationField.h"
#include "GameFramework/Actor.h"

#include <memory>
#include <vector>
#include "WarmRegionsActor.generated.h"

class ASuccession;
class UBoxComponent;
class UProceduralMeshComponent;

namespace WarmRegionsArt
{
// What every peer reads from its own command line. Pass the same flags to the server and clients.
struct FStart
{
    uint32 Seed = 73; // -WarmPlanetSeed=N: the planet whose rain shadow the ride follows.
    int32 Step = 240; // -WarmPlanetStep=N. Both are ignored with PlanetGround, whose snapshot is used.
};
HORSEGAME_API FStart FromCommandLine(const TCHAR* CommandLine);

// Applies a ride to Succession's settings when it was made for this field; returns false and leaves
// the settings alone otherwise. The feature installs this as SuccessionArt::SettingsHook().
HORSEGAME_API bool ApplyRide(succession::Settings& Settings, const genfield::Field& Field, const std::shared_ptr<const warm::Ride>& Ride);
} // namespace WarmRegionsArt

// The warm regions on every patch: this slice's forms, the warm families' trees drawn from
// Succession's lives, the sand, crust, pool and split rocks. The server spawns it and replicates
// only digests: every peer, the dedicated server included, plans the same forms and builds the same
// split-rock collision from the field, the ride and Succession's lives, so a late joiner rebuilds
// the present from Succession's replicated ledger.
UCLASS(NotPlaceable)
class HORSEGAME_API AWarmRegions : public AActor
{
    GENERATED_BODY()
public:
    AWarmRegions();
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    static AWarmRegions* Find(const UWorld* World);

    bool IsBuilt() const { return bBuilt; }
    // A digest of every patch's warm plan. The server replicates its own and the Succession life it
    // was planned against, so a client compares like with like.
    uint64 PlanDigest() const { return LocalDigest; }
    uint64 AuthorityDigest() const { return ServerDigest; }
    uint64 RideDigest() const { return LocalRide; }
    uint64 AuthorityRide() const { return ServerRide; }
    bool MatchesAuthority() const
    {
        return bBuilt && ServerDigest != 0 && LocalRide == ServerRide && BuiltLife == ServerLife && LocalDigest == ServerDigest;
    }
    const std::vector<warm::PatchWarm>& Plans() const { return Built; }
    const warm::Ride* Ride() const { return BuiltRide.get(); }
    int32 SolidCount() const { return Solids.Num(); }
    // The collision component of a split-rock half, by solid id, or null.
    UBoxComponent* SolidFor(uint64 Id) const;

private:
    void Rebuild(const AGenerationField& Field, const ASuccession& Surface, std::shared_ptr<const warm::Ride> Ride);

    UPROPERTY(Replicated)
    uint64 ServerRide = 0;

    UPROPERTY(Replicated)
    uint64 ServerDigest = 0;

    // The Succession life digest the server planned against.
    UPROPERTY(Replicated)
    uint64 ServerLife = 0;

    UPROPERTY()
    TArray<TObjectPtr<UBoxComponent>> Solids;

    UPROPERTY()
    TArray<TObjectPtr<UProceduralMeshComponent>> Meshes;

    std::shared_ptr<const warm::Ride> BuiltRide;
    std::vector<warm::PatchWarm> Built;
    bool bBuilt = false;
    uint64 LocalDigest = 0, LocalRide = 0, BuiltLife = 0, BuiltField = 0;
    uint32 BuiltSeason = ~0u;
};

// Opt-in on every process: -PastureFeatures=GenerationField,Succession,WarmRegions, with
// -FieldPatches=4x1 to keep the whole ride inside the built-in arena (6x1 gives each of the six
// regions its own patch, but the last two stand beyond the arena's east wall). Registers the warm families and biomes with
// Succession, wraps the field's ground with dunes, hollows and the pan, and tells Succession each
// patch's warm region.
UCLASS()
class HORSEGAME_API UWarmRegionsFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
    virtual void OnWorldBeginPlay(UWorld& World) override;

    // The ride for the field as built on this peer, or null until the field has asked for its ground.
    std::shared_ptr<const warm::Ride> CurrentRide() const { return Ride; }
    const FString& Refusal() const { return Why; }

private:
    bool Fill(genfield::Field& Next);

    FGenerationFieldSource Previous;
    std::shared_ptr<const warm::Ride> Ride;
    std::shared_ptr<const genfield::Ground> Wrapped; // The ground handed to the field.
    const genfield::Ground* WrappedOn = nullptr;     // The ground it wraps.
    TArray<double> WrappedLayout;                    // GenerationFieldMesh::PackLayout of it.
    FIntPoint WrappedPatches = FIntPoint(0, 0);
    uint64 WrappedSeed = 0;
    planetground::Snapshot Own; // Simulated here when PlanetGround is off.
    WarmRegionsArt::FStart Start;
    succession::Registry Saved; // Succession's registry before this feature added to it.
    bool bRegistered = false;
    FString Why;
};
