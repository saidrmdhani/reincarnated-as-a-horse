#pragma once

#include "CoreMinimal.h"
#include "Features/MeadowVista/Vista.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "MeadowVistaActor.generated.h"

class UDirectionalLightComponent;
class UMaterialInterface;
class UProceduralMeshComponent;
class UStaticMesh;

namespace MeadowVistaArt
{
struct FSolidBox
{
    FTransform Transform; // Box centre and yaw.
    FVector Extent;       // Half size, as UBoxComponent takes it.
};

// Collision for the farm's reachable solid parts, straight from Vista.h footprints. Server and
// clients build the same boxes from the same replicated placement.
HORSEGAME_API TArray<FSolidBox> SolidBoxes(const vista::Place& At);
HORSEGAME_API FString MeshPath(vista::Kind Kind);
// -MeadowHour=16 -MeadowWind=0.5 -MeadowWindYaw=35 -FarmAt=3800,-1500,0
HORSEGAME_API double HourFrom(const TCHAR* CommandLine);
HORSEGAME_API vista::Wind WindFrom(const TCHAR* CommandLine);
HORSEGAME_API vista::Place PlaceFrom(const TCHAR* CommandLine);
// Directional lights that render in this world: visible, registered and lighting the world.
HORSEGAME_API int32 ActiveSuns(const UWorld* World);
// Hands the backdrop a snow line (see vista::backdrop's capLine) and rebuilds any backdrop in the
// world with it. An empty function restores the default caps.
HORSEGAME_API void SetSnowLine(UWorld* World, std::function<double(double X, double Y, double Height)> Line);
} // namespace MeadowVistaArt

// The afternoon preset applied on one peer. It drives the map's own sun if it has one (the arena's
// sun lives on the game state) and adds a sun only when there is none, so there is never a second
// one. It adds sky, height fog and a fixed-exposure post-process volume where the map lacks them.
UCLASS(NotPlaceable)
class AMeadowLight : public AActor
{
    GENERATED_BODY()
public:
    AMeadowLight();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;

    // Replaces the afternoon preset this light applies to the sun, for a feature that feeds the
    // #69 inputs from its own sky (LocalSky), and applies it to the sun at once if there is one
    // yet. Without a call nothing changes.
    void SetPreset(const vista::Light& Light);
    const vista::Light& GetPreset() const { return Preset; }

private:
    mutable TWeakObjectPtr<UDirectionalLightComponent> Applied; // The sun the preset was last applied to.
    void Apply(UDirectionalLightComponent& Sun) const;
    vista::Light Preset;
    float Waited = 0;
    bool bRecaptured = false;
    void RecaptureSky();

    UPROPERTY()
    TObjectPtr<AActor> OwnSun;
    UPROPERTY()
    TObjectPtr<AActor> Sky;
};

// Distant pale peaks and a pine ridge outside the arena walls. Decoration only: no collision.
UCLASS(NotPlaceable)
class AMeadowBackdrop : public AActor
{
    GENERATED_BODY()
public:
    AMeadowBackdrop();
    virtual void BeginPlay() override;
    void Rebuild();

private:
    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Ridge;
};

// The stable, paddock fence and windmill. The server spawns it and replicates only the placement
// and wind. Every peer builds the same pieces and solid boxes, and turns the fan from server time.
UCLASS(NotPlaceable)
class AMeadowFarm : public AActor
{
    GENERATED_BODY()
public:
    AMeadowFarm();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    static AMeadowFarm* Find(const UWorld* World);
    void Configure(const vista::Place& At, const vista::Wind& InWind);
    bool IsBuilt() const { return bBuilt; }
    vista::Place Placement() const { return {PlaceX, PlaceY, PlaceYaw}; }
    vista::Wind WindInput() const { return {0, WindStrength}; }
    // The fan's current angle about its axle, degrees in [0, 360).
    double FanDegrees() const;
    // The server time the fan's angle was last set from, or a negative value before the first tick.
    double FanAppliedAt() const { return FanServerTime; }

private:
    UPROPERTY(Replicated)
    double PlaceX = 3800;
    UPROPERTY(Replicated)
    double PlaceY = -1500;
    UPROPERTY(Replicated)
    double PlaceYaw = 0;
    UPROPERTY(Replicated)
    float WindStrength = 0.5f;

    UPROPERTY()
    TObjectPtr<USceneComponent> FanPivot;

    void Build();
    bool bBuilt = false;
    double FanServerTime = -1;
};

// Opt-in, each usable alone: -PastureFeatures=MeadowLight, MeadowBackdrop, MeadowFarm.
UCLASS()
class UMeadowLightFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;
};

UCLASS()
class UMeadowBackdropFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;
};

UCLASS()
class UMeadowFarmFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;
};
