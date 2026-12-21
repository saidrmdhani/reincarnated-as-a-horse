#pragma once

#include "Components/ActorComponent.h"
#include "Foundation/PastureFeature.h"
#include "PinePostcard.generated.h"

// Opt-in gameplay camera capture for reviewing the approach without the editor.
// -PineTour gallops the trail and back. -PineStream wades into the stream beside the bridge.
// -PineRide drives the same route without capturing, for a second horse or a performance run.
// -PineShots walks onto the bridge, stops, and captures the art-review views in order: the riding
// camera, the bridge from the bank, the stream at water level, the darkest pines, the valley from
// above, and back toward the start from the cabin bend.
UCLASS()
class UPinePostcardFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;
private:
    FTimerHandle FilmTimer;
};

UCLASS()
class UPineGuide : public UActorComponent
{
    GENERATED_BODY()
public:
    UPineGuide();
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick) override;

    bool bStream = false;
    bool bShots = false;
    bool bCapture = true;
    bool bCrossing = false;
    // Loop the route until the process exits.
    bool bRepeat = false;

private:
    float Elapsed = 0;
    float NextShot = 0;
    int32 Shots = 0;
    int32 Requested = -1;
    TWeakObjectPtr<class ACameraActor> Camera;
    FVector LastAt = FVector::ZeroVector;
    float Stuck = 0;
    int32 Lane = 0;
    int32 CrossingPoint = 0;
    int32 CrossingParkingSide = 0;
    bool bWadedFord = false;
    bool bCrossedHighSpan = false;
    void RideCrossing(AHorseRunner& Horse, APlayerController& Controller, float DeltaTime);
    void Shoot(AHorseRunner& Horse, float T);
};
