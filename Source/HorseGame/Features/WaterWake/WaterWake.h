#pragma once

#include "Components/ActorComponent.h"
#include "Features/WaterWake/Ripples.h"
#include "Foundation/PastureFeature.h"
#include "WaterWake.generated.h"

class AHorseRunner;
class UInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class UStaticMesh;
class UTexture2D;

// Water that answers what moves in it: every leg draws its own wake, a hoof throws water by how hard
// it breaks the surface, drops ring where they fall, and foam runs off with the current.
// Drawn by each client from the horses it sees, so nothing replicates.
UCLASS()
class UWaterWakeFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    UWaterWakeFeature();
    virtual void OnWorldBeginPlay(UWorld& World) override;

    UPROPERTY()
    TObjectPtr<UStaticMesh> Drop;
};

UCLASS()
class UWaterWake : public UActorComponent
{
    GENERATED_BODY()
public:
    UWaterWake();
    // Sheet is a stream whose material carries Ripples. Its current runs along +Y at Flow cm/s.
    void Setup(UStaticMeshComponent& Sheet, UStaticMesh& Drop, double Middle, double Flow);
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick) override;

    const wake::Ripples& Water() const { return Field; }
    int32 Drops() const { return Flying; }
    static UWaterWake* Find(const UWorld* World);

private:
    struct FLeg
    {
        FVector At = FVector::ZeroVector;
        double Rose = 0; // how fast it moved up or down last frame
        float Drip = 0;  // s of dripping left
        float Owed = 0;  // part of a drop still to be thrown
        int32 Steps = 0;
        bool bKnown = false;
    };
    struct FLegs
    {
        FLeg Leg[4];
    };

    void Stir(const AHorseRunner& Horse, FLegs& Legs, float Dt);
    void Throw(const FVector& At, const FVector& Velocity, float Size);
    void Splash(const FVector& Hoof, const FVector& Velocity, float Much);
    void Fly(float Dt);
    void Paint();

    UPROPERTY()
    TObjectPtr<UTexture2D> Picture;

    UPROPERTY()
    TObjectPtr<UMaterialInstanceDynamic> Skin;

    UPROPERTY()
    TObjectPtr<UInstancedStaticMeshComponent> Pool;

    wake::Ripples Field;
    TArray<wake::Drop> Air;
    TMap<TWeakObjectPtr<AHorseRunner>, FLegs> Horses;
    int32 Next = 0, Flying = 0;
    double Level = 0;
    bool bPainted = false;
    FRandomStream Random{23};
};
