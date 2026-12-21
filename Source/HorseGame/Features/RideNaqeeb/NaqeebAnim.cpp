#include "Features/RideNaqeeb/NaqeebAnim.h"
#include "Features/RideNaqeeb/NaqeebBonePose.h"
#include "Animation/AnimSequence.h"
#include "AnimationRuntime.h"

namespace
{
// Component-space rotation of a bone's parents.
FQuat ParentRotation(const FCompactPose& Pose, FCompactPoseBoneIndex Bone)
{
    FQuat Parent = FQuat::Identity;
    const FBoneContainer& Bones = Pose.GetBoneContainer();
    for (FCompactPoseBoneIndex Up = Bones.GetParentBoneIndex(Bone); Up != INDEX_NONE; Up = Bones.GetParentBoneIndex(Up))
        Parent = Pose[Up].GetRotation() * Parent;
    return Parent;
}

FCompactPoseBoneIndex FindBone(const FBoneContainer& Bones, FName Name)
{
    const int32 Mesh = Bones.GetPoseBoneIndexForBoneName(Name);
    return Mesh == INDEX_NONE ? FCompactPoseBoneIndex(INDEX_NONE) : Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Mesh));
}
} // namespace

void FNaqeebAnimProxy::PreUpdate(UAnimInstance* Instance, float DeltaSeconds)
{
    FAnimInstanceProxy::PreUpdate(Instance, DeltaSeconds);
    Pose = CastChecked<UNaqeebAnim>(Instance)->Pose;
}

bool FNaqeebAnimProxy::Evaluate(FPoseContext& Output)
{
    auto Sample = [](UAnimSequence* Clip, float Time, FPoseContext& Into) {
        if (!Clip)
        {
            Into.ResetToRefPose();
            return;
        }
        FAnimationPoseData Data(Into);
        Clip->GetAnimationPose(Data, FAnimExtractContext(double(Time), false, {}, true));
    };
    float Total = 0;
    for (int32 I = 0; I < 6; ++I)
    {
        const float Weight = Pose.Weights[I];
        if (Weight <= 0)
            continue;
        if (Total == 0)
            Sample(Pose.Clips[I], Pose.Times[I], Output);
        else
        {
            FPoseContext Layer(Output);
            Sample(Pose.Clips[I], Pose.Times[I], Layer);
            FAnimationPoseData Blended(Output), Other(Layer);
            FAnimationRuntime::BlendTwoPosesTogetherInPlace(Blended, Other, Total / (Total + Weight));
        }
        Total += Weight;
    }

    // Offsets rotate bones about component-space axes, so they are independent of how the bones
    // were oriented in Blender. The model faces -X; +Y is lateral and +Z is up.
    const FBoneContainer& Bones = Output.Pose.GetBoneContainer();

    for (const FNaqeebBoneTurn& Turn : Pose.Turns)
    {
        const FCompactPoseBoneIndex Bone = FindBone(Bones, Turn.Bone);
        if (Bone == INDEX_NONE)
            continue;
        const FQuat Parent = ParentRotation(Output.Pose, Bone);
        FTransform& Local = Output.Pose[Bone];
        NaqeebAnimation::ApplyBoneTurn(Local, Bones.GetRefPoseTransform(Bone), Parent, Turn.Turn, Turn.Shift, Turn.Still);
    }

    // The head turns at the poll and carries the ears and anything worn on it.
    if (!FMath::IsNearlyZero(Pose.HeadSpin))
    {
        const FCompactPoseBoneIndex Head = FindBone(Bones, TEXT("Head"));
        if (Head != INDEX_NONE)
        {
            const FQuat Parent = ParentRotation(Output.Pose, Head);
            const FQuat Offset(FVector::UpVector, FMath::DegreesToRadians(Pose.HeadSpin));
            FTransform& Local = Output.Pose[Head];
            Local.SetRotation((Parent.Inverse() * Offset * Parent * Local.GetRotation()).GetNormalized());
        }
    }

    if (FMath::IsNearlyZero(Pose.TailSwing) && FMath::IsNearlyZero(Pose.TailLift))
        return true;
    FCompactPoseBoneIndex Bone = FindBone(Bones, TEXT("Tail1"));
    if (Bone == INDEX_NONE)
        return true;
    FQuat Parent = ParentRotation(Output.Pose, Bone);
    static const FName Names[] = {TEXT("Tail1"), TEXT("Tail2"), TEXT("Tail3"), TEXT("Tail4"), TEXT("Tail5")};
    for (int32 I = 0; I < UE_ARRAY_COUNT(Names); ++I)
    {
        Bone = FindBone(Bones, Names[I]);
        if (Bone == INDEX_NONE)
            break;
        // Later segments bend more, like a hanging rope.
        const float Share = (0.12f + 0.06f * I);
        const FQuat Offset = FQuat(FVector::UpVector, FMath::DegreesToRadians(Pose.TailSwing * Share)) *
                             FQuat(FVector::RightVector, FMath::DegreesToRadians(-Pose.TailLift * Share));
        FTransform& Local = Output.Pose[Bone];
        Local.SetRotation((Parent.Inverse() * Offset * Parent * Local.GetRotation()).GetNormalized());
        Parent = Parent * Local.GetRotation();
    }
    return true;
}
