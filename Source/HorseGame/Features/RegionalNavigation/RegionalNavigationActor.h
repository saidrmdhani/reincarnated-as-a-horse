#pragma once
#include "CoreMinimal.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "RegionalNavigationActor.generated.h"
class UAudioComponent;
class USceneComponent;

// Locally derived from GlobeEntry's validated region on every peer; no per-object replication.
UCLASS(NotPlaceable)
class HORSEGAME_API ARegionalNavigation : public AActor
{
    GENERATED_BODY()
public:
    ARegionalNavigation();
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
private:
    UPROPERTY() TObjectPtr<USceneComponent> Rotor;
    UPROPERTY() TObjectPtr<UAudioComponent> Creek;
    bool bAttempted = false;
    float SoundRetry = 0;
    FVector Water = FVector::ZeroVector;
};

UCLASS()
class HORSEGAME_API URegionalNavigationFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;
};
