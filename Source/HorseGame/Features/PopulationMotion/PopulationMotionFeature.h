#pragma once

#include "CoreMinimal.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "PopulationMotionFeature.generated.h"

// One authority-selected cell of the live atlas. The values are aggregate
// observations, not individual animals or proof of predator behaviour.
USTRUCT()
struct FPopulationMotionObservation
{
    GENERATED_BODY()

    UPROPERTY() bool bAvailable = false;
    UPROPERTY() int32 Site = INDEX_NONE;
    UPROPERTY() int32 Step = 0;
    UPROPERTY() double GrazerDensity = 0;
    UPROPERTY() double PredatorDensity = 0;
    UPROPERTY() double Forage = 0;
    UPROPERTY() double SurfaceWater = 0;
    UPROPERTY() int32 Origin = 0;
    UPROPERTY() int32 Genes = 0;
};

UCLASS()
class HORSEGAME_API APopulationMotionObserver : public AActor
{
    GENERATED_BODY()
public:
    APopulationMotionObserver();
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    // Replicates as one property so clients cannot combine fields from
    // different atlas samples; late joiners receive the current snapshot.
    UPROPERTY(Replicated) FPopulationMotionObservation Observation;

private:
    float Accumulator = 0;
    void RefreshObservation();
};

// Opt in along with Planet: -PastureFeatures=Planet,PopulationMotion.
UCLASS()
class HORSEGAME_API UPopulationMotionFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;
};
