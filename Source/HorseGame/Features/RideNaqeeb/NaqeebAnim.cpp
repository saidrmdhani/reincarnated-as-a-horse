#include "Features/RideNaqeeb/NaqeebAnim.h"
#include "Features/RideNaqeeb/NaqeebBonePose.h"
#include "Foundation/LowPolyMesh.h"
#include "Animation/AnimSequence.h"
#include "AnimationRuntime.h"

namespace
{
lowpoly::Vec Plain(const FVector& V) { return {V.X, V.Y, V.Z}; }
lowpoly::Quat Plain(const FQuat& Q) { return {Q.X, Q.Y, Q.Z, Q.W}; }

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
    Due += Pose.Moment.footing.dt;
    bCut |= Pose.bCut;
}

void FNaqeebAnimProxy::PostEvaluate(UAnimInstance* Instance)
{
    FAnimInstanceProxy::PostEvaluate(Instance);
    CastChecked<UNaqeebAnim>(Instance)->Hooves = Motion.legs.hooves;
}

// Moves the clip pose under the horse's own weight. False when this mesh lacks a bone it needs.
bool FNaqeebAnimProxy::Ride(FPoseContext& Output)
{
    const FBoneContainer& Bones = Output.Pose.GetBoneContainer();
    static const TArray<FName> Names = [] {
        TArray<FName> All;
        for (const char* Name : ride::kName)
            All.Add(FName(ANSI_TO_TCHAR(Name)));
        return All;
    }();
    TStaticArray<FCompactPoseBoneIndex, ride::kBones> Index(InPlace, INDEX_NONE);
    FQuat Rest[ride::kBones], Now[ride::kBones];
    FTransform Still[ride::kBones], Placed[ride::kBones];
    ride::Pose Body, Stand;
    for (int32 I = 0; I < ride::kBones; ++I)
    {
        Index[I] = FindBone(Bones, Names[I]);
        if (Index[I] == INDEX_NONE)
            return false;
        const int32 Parent = ride::kParent[I];
        Still[I] = Bones.GetRefPoseTransform(Index[I]);
        Placed[I] = Output.Pose[Index[I]];
        if (Parent >= 0)
        {
            Still[I] *= Still[Parent];
            Placed[I] *= Placed[Parent];
        }
        Rest[I] = Still[I].GetRotation();
        Stand.at[I] = Plain(Still[I].GetLocation());
        Body.at[I] = Plain(Placed[I].GetLocation());
        Body.turn[I] = Plain((Placed[I].GetRotation() * Rest[I].Inverse()).GetNormalized());
    }

    if (bCut)
        Motion.reset();
    bCut = false;
    ride::Moment Moment = Pose.Moment;
    Moment.footing.dt = Due;
    Due = 0;
    Motion.step(Body, Stand, Moment);

    for (int32 I = 0; I < ride::kBones; ++I)
    {
        const int32 Parent = ride::kParent[I];
        Now[I] = (LowPolyMesh::ToUnreal(Body.turn[I]) * Rest[I]).GetNormalized();
        FTransform& Local = Output.Pose[Index[I]];
        const FQuat Up = Parent >= 0 ? Now[Parent] : FQuat::Identity;
        Local.SetRotation((Up.Inverse() * Now[I]).GetNormalized());
        if (I == ride::Pelvis)
            Local.SetTranslation(Up.UnrotateVector(LowPolyMesh::ToUnreal(Body.at[I] - Body.at[Parent])));
    }
    for (int32 I = 0; I < ride::kLocks; ++I)
    {
        static const TArray<FName> Locks = [] {
            TArray<FName> All;
            for (const ride::Lock& Lock : ride::kMane)
                All.Add(FName(ANSI_TO_TCHAR(Lock.name)));
            return All;
        }();
        const FCompactPoseBoneIndex Bone = FindBone(Bones, Locks[I]);
        if (Bone == INDEX_NONE)
            continue; // Classic Naqeeb keeps a stiff mane.
        const int32 Parent = MakeArrayView(Index).IndexOfByKey(Bones.GetParentBoneIndex(Bone));
        if (!ensure(Parent != INDEX_NONE))
            continue;
        const FQuat Lies = (LowPolyMesh::ToUnreal(Motion.mane.turn[I]) * Rest[Parent] * Bones.GetRefPoseTransform(Bone).GetRotation()).GetNormalized();
        FTransform& Local = Output.Pose[Bone];
        Local.SetRotation((Now[Parent].Inverse() * Lies).GetNormalized());
        Local.SetTranslation(Now[Parent].UnrotateVector(LowPolyMesh::ToUnreal(Motion.mane.at[I] - Body.at[Parent])));
    }
    // The ribs swell with each breath. The chest keeps its place and size.
    const double Swell = 1 + Moment.carriage.barrel * Moment.body;
    FTransform &Ribs = Output.Pose[Index[ride::Spine]], &Chest = Output.Pose[Index[ride::Chest]];
    Ribs.SetScale3D(Ribs.GetScale3D() * Swell);
    Chest.SetTranslation(Chest.GetTranslation() / Swell);
    Chest.SetScale3D(Chest.GetScale3D() / Swell);
    return true;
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

    const bool bHangs = Pose.bRide && Ride(Output);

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

    if (bHangs || (FMath::IsNearlyZero(Pose.TailSwing) && FMath::IsNearlyZero(Pose.TailLift)))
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
