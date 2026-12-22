#pragma once

#include "Components/ActorComponent.h"
#include "Foundation/PastureFeature.h"
#include "RideFilm.generated.h"

class ACameraActor;
class APlayerController;

// Opt-in review footage: rides the same scripted inputs past the same cameras on every build, at a
// fixed simulation step, so two builds can be compared frame by frame. See Tools/RideFilm/README.md.
UCLASS()
class URideFilmFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;
};

namespace RideFilm
{
enum class EView : uint8 { Game, Side, Hooves, Front, Meadow, Wide, Creature };

struct FCue
{
    float At;
    FKey Key;
    bool bDown;
};

struct FScene
{
    const TCHAR* Name;
    FVector2D Start;
    float Yaw;
    float Seconds;
    EView View;
    TArray<FCue> Cues;
    // Degrees the rider has steered away from the starting heading by this time.
    TFunction<float(float)> Look;
    // Start in front of the nearest creature of this MeadowLife kind instead, on builds that have them.
    int32 Quarry = -1;
};

TArray<FScene> Scenes();
} // namespace RideFilm

UCLASS()
class URideFilm : public UActorComponent
{
    GENERATED_BODY()
public:
    URideFilm();
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    void Begin(class AHorseRunner& Horse, APlayerController& Controller);
    bool FindQuarry(int32 Kind);
    void Aim(AHorseRunner& Horse, APlayerController& Controller, float DeltaTime);
    void Measure(AHorseRunner& Horse);
    void Finish();

    TArray<RideFilm::FScene> Scenes;
    FILE* Frames = nullptr;
    FILE* Table = nullptr;
    int32 Index = -1, Written = 0;
    float Clock = 0, Asked = 0;
    // Eye and focus follow with matched velocity, so a hard stop reads against a steady frame.
    FVector Focus = FVector::ZeroVector, FocusVelocity = FVector::ZeroVector;
    float FloorZ = 0;
    // Where a creature scene is staged: where the horse sets off and which way, where the creature sat, the
    // camera's place before and after the horse sets off, and what the camera is watching.
    FVector Stage = FVector::ZeroVector, Perch = FVector::ZeroVector, Eyes[2] = {FVector::ZeroVector, FVector::ZeroVector}, Gaze = FVector::ZeroVector;
    FVector Swing = FVector::ZeroVector; // from what it is watching to the camera, when it goes along
    float Yaw = 0;
    int32 Prey = 0, Sought = 0; // the creature's slot, and how many places have been searched for one
    bool bSeeking = false;

    UPROPERTY()
    TObjectPtr<ACameraActor> Camera;
};
