#pragma once

#include "CoreMinimal.h"
#include "Components/SkeletalMeshComponent.h"
#include "Foundation/LowPoly.h"
#include "Foundation/PastureFeature.h"
#include "Features/RideNaqeeb/NaqeebAnim.h"
#include "Features/RideNaqeeb/Pace.h"
#include "Features/RideNaqeeb/RidingFeel.h"
#include "RideNaqeeb.generated.h"

class ACharacter;
class UAnimSequence;
class UMaterialInterface;

UCLASS()
class URideNaqeebFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    URideNaqeebFeature();
    virtual void HorseReady(AHorseRunner& Horse) override;

    UPROPERTY()
    TObjectPtr<USkeletalMesh> Model;

    UPROPERTY()
    TObjectPtr<USkeletalMesh> ClassicModel;

    UPROPERTY()
    TArray<TObjectPtr<UAnimSequence>> Clips;

    // A warm Fresnel rim drawn over the coat so Naqeeb separates from grass and shade.
    UPROPERTY()
    TObjectPtr<UMaterialInterface> Rim;
};

UCLASS()
class UNaqeebMesh : public USkeletalMeshComponent
{
    GENERATED_BODY()
public:
    virtual void TickComponent(float Delta, ELevelTick TickType, FActorComponentTickFunction* Tick) override;

    static void LeanCamera(AHorseRunner& Horse, Riding::FFollow& State, float Delta);
    static void PositionCamera(AHorseRunner& Horse, Riding::FFollow& State, float Dip, float Delta);

    // The clip the horse is moving into and its position. Null while standing.
    UAnimSequence* CurrentClip() const { return Clip; }
    float CurrentTime() const { return Time; }

    // Degrees the head turns about the up axis at the poll. Other slices set it each frame
    // (SpinJump); RideNaqeeb never changes it.
    float HeadSpin = 0;

    // Bones that other slices move on top of the gait: one list per slice, parents before
    // children. Each slice sets only its own, every frame before this mesh ticks.
    TMap<FName, TArray<FNaqeebBoneTurn>> Turns;

    // The air around the horse in the world, cm/s. It moves the tail and mane. The weather sets it.
    FVector Wind = FVector(60, 190, 0);
    // cm of water or snow around the legs.
    float Deep = 0;

    // Something stirred nearby: birds going up, a branch coming down. The ears and head turn to it for a
    // moment. It never moves the camera or the controls.
    void Notice(const FVector& At, float Strength);

    // How the horse carries itself, and its hooves at the last pose.
    const ride::Carriage& GetCarriage() const { return Carriage; }
    const std::array<ride::Hoof, ride::kLegs>& GetHooves() const;

    // Replaces one slice's list. An empty pose removes it. Joints are numbered as in RestJoints.
    void SetTurns(FName Slice, const std::vector<lowpoly::BoneTurn>& Bones);

    // The skeleton's joints at rest in component space, parents first.
    static std::vector<lowpoly::Joint> RestJoints(const USkeletalMesh& Model);

    UPROPERTY()
    TObjectPtr<URideNaqeebFeature> Feature;

private:
    void Feel(class AHorseRunner& Horse, float Delta, bool bFalling, float Speed);
    void Carry(AHorseRunner& Horse, float Delta, bool bFalling);
    ride::Ground FindGround(const AHorseRunner& Horse, const lowpoly::Vec& Near, double Feet) const;

    UPROPERTY()
    TObjectPtr<UAnimSequence> Clip;

    float TakeoffZ = 0, AirT = 0;
    bool bKnowTakeoff = false;
    Riding::FBlend Blend;
    Riding::FImpact Impact;
    Riding::FSpring Swing;
    Riding::FFollow Follow;
    float Phase = 0, Time = 0;
    float Lift = 0, Fov = 90;
    ride::Body Body;
    ride::Carriage Carriage;
    ride::Moment Moment;
    int32 Stride = -1;
    float StrideRate = 0;
    double Rise = 0, Cross = 0; // the ground under the hooves, degrees
    double HeadFree = 1;
    FVector Heard = FVector::ZeroVector;
    float Alarm = 0, Heeding = 0; // how much it matters, and seconds left to look at it
    bool bCut = false;
    float Cue = 0;
    TArray<int32, TInlineAllocator<8>> GaitCues;
    bool bTookOff = false;

    UFUNCTION()
    void MovementChanged(ACharacter* Character, EMovementMode Previous, uint8 PreviousCustomMode);
    friend class URideNaqeebFeature;
    friend class FRideCameraTeleport;
    bool bMoving = false;
    int32 LastGait = -1;
};
