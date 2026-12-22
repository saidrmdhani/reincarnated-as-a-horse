#pragma once

#include "Animation/AnimInstance.h"
#include "Animation/AnimInstanceProxy.h"
#include "Features/RideNaqeeb/Motion.h"
#include "NaqeebAnim.generated.h"

class UAnimSequence;

// A turn, and optionally a move, that another slice adds to one bone on top of the gait pose.
struct FNaqeebBoneTurn
{
    FName Bone;
    FQuat Turn = FQuat::Identity; // about component-space axes, after the bone's parents have moved
    FVector Shift = FVector::ZeroVector; // component space, cm
    float Still = 0; // 1 replaces the gait under this bone with the rest pose, 0 keeps it
};

// The feature retains all clips for the lifetime of the mesh.
struct FNaqeebPose
{
    UAnimSequence* Clips[6] = {};
    float Times[6] = {};
    float Weights[6] = {0, 0, 0, 0, 0, 1};
    float TailSwing = 0; // degrees about the up axis, spread along the tail
    float TailLift = 0; // degrees, positive raises the tail
    float HeadSpin = 0; // degrees about the up axis, turning the head at the poll
    TArray<FNaqeebBoneTurn> Turns; // parents before children

    // How the horse carries itself this frame. Without it the clips play as authored.
    ride::Moment Moment;
    bool bRide = false;
    bool bCut = false; // the horse was moved, so nothing carries over
};

struct FNaqeebAnimProxy : public FAnimInstanceProxy
{
    using FAnimInstanceProxy::FAnimInstanceProxy;
    virtual void PreUpdate(UAnimInstance* Instance, float DeltaSeconds) override;
    virtual bool Evaluate(FPoseContext& Output) override;
    virtual void PostEvaluate(UAnimInstance* Instance) override;

    FNaqeebPose Pose;

private:
    bool Ride(FPoseContext& Output);

    ride::Motion Motion;
    double Due = 0; // seconds since the last pose
    bool bCut = false;
};

// Samples Naqeeb's clips directly, without an Animation Blueprint.
UCLASS(Transient, NotBlueprintable)
class UNaqeebAnim : public UAnimInstance
{
    GENERATED_BODY()
public:
    FNaqeebPose Pose;

    // Where the hooves are and what they did, from the last pose.
    std::array<ride::Hoof, ride::kLegs> Hooves{};

protected:
    virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override { return new FNaqeebAnimProxy(this); }
};
