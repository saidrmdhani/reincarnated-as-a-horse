#pragma once

#include "Components/ActorComponent.h"
#include "HoofSpray.generated.h"

class AHorseRunner;
class UInstancedStaticMeshComponent;
class UStaticMesh;

// Client-side hoofbeat feedback on soft ground: flecks of mud and powder snow. GroundStir raises dry
// ground and WaterWake answers in the stream.
// Small fixed pools of low-poly instances shrink away instead of fading.
UCLASS()
class UHoofSpray : public UActorComponent
{
    GENERATED_BODY()
public:
    UHoofSpray();
    void Setup(UStaticMesh* Droplet, UStaticMesh* Puff);
    virtual void OnRegister() override;
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick) override;

    enum EKind : uint8 { Droplet, Puff, Kinds };

    // Footfalls per second for a horse moving at Speed in a gait, from Naqeeb's stride cycles.
    static void Advance(EKind Kind, FVector& Location, FVector& Velocity, double Dt);
    static float BeatRate(uint8 Gait, float Speed);

private:
    struct FBit
    {
        FVector Location, Velocity;
        float Age = 0, Life = 0, Size = 1, Yaw = 0, Mud = 0;
    };
    struct FRider
    {
        float Beat = 0;
        bool bFalling = false;
    };

    void Footfall(const AHorseRunner& Horse, const FVector& Hoof, uint8 Surface, int32 Burst);
    void Emit(EKind Kind, const FVector& Location, const FVector& Velocity, float Life, float Size, float Mud = 0);

    UPROPERTY()
    TArray<TObjectPtr<UStaticMesh>> Meshes;

    UPROPERTY()
    TArray<TObjectPtr<UInstancedStaticMeshComponent>> Pools;

    TArray<FBit> Bits[Kinds];
    int32 Next[Kinds] = {};
    TMap<TWeakObjectPtr<AHorseRunner>, FRider> Riders;
    // Real hoof plants from the Weather slice; without it, beats are estimated from the gait.
    bool bPlants = false;
    FRandomStream Random{17};
};
