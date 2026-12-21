#pragma once

#include "Components/ActorComponent.h"
#include "Features/MeadowCover/MeadowCoverActor.h"
#include "Foundation/PastureFeature.h"
#include "ValleyMotion.generated.h"

class UMaterialParameterCollection;
class UStaticMesh;

namespace Weather
{
enum class ESurface : uint8;
}

UCLASS()
class UValleyMotionFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    UValleyMotionFeature();
    virtual void OnWorldBeginPlay(UWorld& World) override;

    UPROPERTY()
    TObjectPtr<UMaterialParameterCollection> Weather;

    // Instanced meadow tufts and pooled hoof spray: droplet, dust puff and ripple ring.
    UPROPERTY()
    TObjectPtr<UStaticMesh> Tuft;

    // Flowers, ferns, reeds and shrubs, in the order of PineValley::FloraNames.
    UPROPERTY()
    TArray<TObjectPtr<UStaticMesh>> Flora;

    UPROPERTY()
    TArray<TObjectPtr<UStaticMesh>> Spray;
};

UCLASS()
class UValleyMotion : public UActorComponent
{
    GENERATED_BODY()
public:
    UValleyMotion();
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick) override;

    TWeakObjectPtr<AActor> Sails, Clouds, Current, Birds;
    FVector Hub = FVector::ZeroVector;

    UPROPERTY()
    TObjectPtr<UMaterialParameterCollection> Weather;

private:
    MeadowCoverArt::FHoofWakes Wakes;
};

namespace PineValley
{
// Centre line of the trail in Unreal units, matching Tools/PineValley/model.py after the FBX
// import mirrors Blender's Y axis.
float TrailY(float X);
void InstallCollision(UWorld& World);
// The shallow channel under the bridge.
bool InStream(const FVector& Location);
Weather::ESurface HoofSurface(const FVector& Hoof);
// Deterministic meadow tufts around the trail. Keeps the trail, stream and buildings clear.
TArray<FTransform> MeadowTufts();
inline const TCHAR* const FloraNames[] = {TEXT("BloomGold"), TEXT("BloomDaisy"), TEXT("BloomViolet"), TEXT("BloomPoppy"),
                                          TEXT("Fern"), TEXT("Shrub"), TEXT("Reed")};
// Drifts of one flower at a time, ferns and shrubs in the glades and reeds along the banks.
TArray<TArray<FTransform>> MeadowFlora();
} // namespace PineValley
