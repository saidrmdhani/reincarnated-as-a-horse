#pragma once

#include "Components/ActorComponent.h"
#include "Features/Weather/WeatherModel.h"
#include "HorseWeathering.generated.h"

class AHorseRunner;
class UInstancedStaticMeshComponent;
class UNaqeebMesh;
class UPrimitiveComponent;
class UStaticMesh;

namespace Weather
{
// What a hoof lands on. Levels describe their own ground with a classifier; without one every
// footfall is soft ground.
enum class ESurface : uint8 { Grass, Trail, Wood, Stone, Water, Snow };

using FSurfaceClassifier = TFunction<ESurface(const FVector& Hoof)>;
HORSEGAME_API void SetSurfaceClassifier(const UWorld* World, FSurfaceClassifier Classifier);
HORSEGAME_API ESurface SurfaceAt(const UWorld* World, const FVector& Hoof);

// The visible record of a horse's ride, all 0..1. Every peer estimates it locally from what it
// already sees (position, speed, gait, weather), so nothing extra replicates.
struct FCoat
{
    float LegWet = 0, BodyWet = 0, Mud = 0, Dust = 0, Snow = 0;
};

struct FExposure
{
    FAir Air;
    FGround Ground;
    ESurface Surface = ESurface::Grass;
    float Speed = 0;      // cm/s
    float Immersion = 0;  // 0 dry, 1 hooves in water
    float Sun = 1;        // direct sun reaching the horse, 0..1
};

// One step of the coat. Water wets the legs first, rain the back; mud builds behind the fetlocks on
// wet soil at speed and washes off in the stream; snow settles on the back and shakes off at a gallop.
HORSEGAME_API void Wear(FCoat& Coat, const FExposure& Exposure, float Dt);
} // namespace Weather

// Rendered clients: one per world. Gives every horse the wind where it stands, takes each hoof plant
// from the horse's own legs and leaves a print that matches the ground and the weather, writes each horse's coat state
// into its meshes' custom primitive data for the coat materials, and reports plants to listeners
// such as sound and spray.
UCLASS()
class HORSEGAME_API UHorseWeathering : public UActorComponent
{
    GENERATED_BODY()
public:
    UHorseWeathering();
    virtual void OnRegister() override;
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick) override;

    UPROPERTY()
    TObjectPtr<UStaticMesh> PrintMesh;

    // Custom primitive data slots read by the coat materials.
    static constexpr int32 FirstSlot = 0;

    struct FPlant
    {
        TWeakObjectPtr<AHorseRunner> Horse;
        FVector Hoof;
        Weather::ESurface Surface;
        float Speed;
        bool bHeavy; // a landing
        float Force; // 1 is a gallop stride, 0 a shift of weight
    };
    DECLARE_MULTICAST_DELEGATE_OneParam(FPlanted, const FPlant&);
    FPlanted Planted;

    static UHorseWeathering* Find(const UWorld* World);

private:
    struct FRider
    {
        Weather::FCoat Coat;
        int32 Steps[4] = {};     // plants already reported
        bool bLanding[4] = {};   // the next plant takes the weight of a landing
        float Landed = 0;        // seconds since touchdown
        bool bFalling = false;
        TWeakObjectPtr<UNaqeebMesh> Mesh;
    };
    struct FPrint
    {
        float Age = 0, Life = 0;
        uint8 Surface = 0;
    };

    void Plant(AHorseRunner& Horse, const FVector& Hoof, float Yaw, bool bHeavy, float Force);
    void Paint(AHorseRunner& Horse, const Weather::FCoat& Coat);

    TMap<TWeakObjectPtr<AHorseRunner>, FRider> Riders;

    UPROPERTY()
    TObjectPtr<UInstancedStaticMeshComponent> Prints;
    TArray<FPrint> PrintState;
    int32 NextPrint = 0;
};
