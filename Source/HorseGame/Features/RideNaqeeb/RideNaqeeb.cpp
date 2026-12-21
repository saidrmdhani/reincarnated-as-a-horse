#include "Features/RideNaqeeb/RideNaqeeb.h"
#include "Features/RideNaqeeb/NaqeebAnim.h"
#include "Foundation/LowPolyMesh.h"
#include "Foundation/RidingMovement.h"
#include "Animation/AnimSequence.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "Materials/MaterialInterface.h"
#include "Pasture.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
constexpr float BoomHeight = 38;
}

URideNaqeebFeature::URideNaqeebFeature()
{
    bEnabledByDefault = true;
    static ConstructorHelpers::FObjectFinder<USkeletalMesh> Naqeeb(TEXT("/Game/Features/RideNaqeeb/Naqeeb.Naqeeb"));
    ClassicModel = Naqeeb.Object;
    static ConstructorHelpers::FObjectFinder<USkeletalMesh> Bay(TEXT("/Game/Features/RideNaqeeb/NaqeebBay.NaqeebBay"));
    Model = Bay.Object;
    for (const TCHAR* Name : {TEXT("Walk"), TEXT("Trot"), TEXT("Canter"), TEXT("Gallop"), TEXT("Jump")})
    {
        const FString Path = FString::Printf(TEXT("/Game/Features/RideNaqeeb/%s.%s"), Name, Name);
        ConstructorHelpers::FObjectFinder<UAnimSequence> Clip(*Path);
        Clips.Add(Clip.Object);
    }
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Glow(TEXT("/Game/Features/RideNaqeeb/Rim.Rim"));
    Rim = Glow.Object;
}

void URideNaqeebFeature::HorseReady(AHorseRunner& Horse)
{
    if (Horse.GetNetMode() == NM_DedicatedServer || !Model || Clips.Contains(nullptr))
        return;

    auto* Mesh = NewObject<UNaqeebMesh>(&Horse);
    Mesh->Feature = this;
    Mesh->SetupAttachment(Horse.GetMesh()); // inherit network smoothing
    Mesh->SetRelativeLocation(FVector(0, 0, -Horse.GetCapsuleComponent()->GetUnscaledCapsuleHalfHeight()));
    Mesh->SetRelativeRotation(FRotator(0, 180, 0));
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetSkeletalMesh(Model);
    Mesh->SetAnimationMode(EAnimationMode::AnimationBlueprint);
    Mesh->SetAnimInstanceClass(UNaqeebAnim::StaticClass());
    if (Rim)
        Mesh->SetOverlayMaterial(Rim);
    Mesh->RegisterComponent();
    // Server adjustments use TeleportPhysics even for small position errors.
    // Preserve the chase lead there. Large jumps still cut by distance.
    Horse.GetRootComponent()->TransformUpdated.AddWeakLambda(Mesh,
        [Mesh](USceneComponent*, EUpdateTransformFlags, ETeleportType Teleport)
        {
            if (Teleport == ETeleportType::None)
                return;
            const auto* Movement = Mesh->GetOwner()->FindComponentByClass<URidingMovement>();
            if (horse::cameraTeleport(Teleport != ETeleportType::None, Movement && Movement->IsApplyingAdjustment()))
                Mesh->Follow.Teleported = true;
        });
    Horse.MovementModeChangedDelegate.AddDynamic(Mesh, &UNaqeebMesh::MovementChanged);
    Horse.GaitSelected.AddWeakLambda(Mesh, [Mesh](EHorseGait Gait)
    {
        // Bound latency even under sustained key spam. Preserve the newest choice.
        if (Mesh->GaitCues.Num() == 8)
            Mesh->GaitCues.RemoveAt(0);
        Mesh->GaitCues.Add(int32(Gait));
    });
    Horse.GetPlaceholder()->SetVisibility(false);
    auto* Boom = Horse.GetBoom();
    Boom->TargetArmLength = 570;
    Boom->TargetOffset.Z = BoomHeight;
    Boom->SetRelativeRotation(FRotator(-16, 28, 0));
    Mesh->AddTickPrerequisiteComponent(Horse.GetCharacterMovement());
    Boom->AddTickPrerequisiteComponent(Mesh);
    Boom->ProbeSize = 22;
    // We sweep the final socket (including lag and dip) using complex scenery.
    Boom->bDoCollisionTest = false;
}

void UNaqeebMesh::MovementChanged(ACharacter* Character, EMovementMode Previous, uint8 PreviousCustomMode)
{
    // A long frame can already be descending by the first pose sample.
    bTookOff |= Previous != MOVE_Falling && Character->GetCharacterMovement()->IsFalling() && Character->GetVelocity().Z > 0;
}

void UNaqeebMesh::TickComponent(float Delta, ELevelTick TickType, FActorComponentTickFunction* Tick)
{
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    const auto* Movement = Horse->GetCharacterMovement();
    const FVector Velocity = Horse->GetVelocity();
    const float Speed = Velocity.Size2D();
    UAnimSequence* Jump = Feature->Clips.Last();
    UAnimSequence* Want = nullptr;
    float Position = 0;
    float Height = 0;
    const bool bFalling = Movement->IsFalling() && Movement->JumpZVelocity > 0;
    const float Z = Horse->GetActorLocation().Z;
    const float Rising = Velocity.Z;
    if (bFalling)
    {
        // Match the authored airborne frames to the capsule's height and vertical velocity,
        // including peers that first become visible partway through a jump.
        const float Authored = Movement->JumpZVelocity;
        const float Gravity = FMath::Max(1.f, -Movement->GetGravityZ());
        if (!bKnowTakeoff)
        {
            // First seen in the air: assume an ordinary jump from a floor below.
            TakeoffZ = Z - FMath::Max(0.f, Authored * Authored - Rising * Rising) / (2 * Gravity);
            bKnowTakeoff = true;
        }
        // Launch speed of the symmetric arc through this height and velocity. It stays at the
        // authored speed for an ordinary jump and rises after a boost in the air (SpinJump).
        const float Launch = FMath::Max(Authored, FMath::Sqrt(FMath::Max(0.f, Rising * Rising + 2 * Gravity * (Z - TakeoffZ))));
        // Never step back through the takeoff frames when a boost lengthens the arc.
        AirT = FMath::Max(Impact.Air ? AirT : 0.f, FMath::Clamp((Launch - Rising) / (2 * Launch), 0.f, 1.f));
        Want = Jump;
        Position = (4 + 23 * AirT) / 30;
        // The Blender pelvis already follows the authored arc. The capsule carries any extra height.
        Height = 2 * Authored * Authored * AirT * (1 - AirT) / Gravity;
    }
    else
    {
        TakeoffZ = Z;
        bKnowTakeoff = true;
    }
    if (!bFalling && Speed > 1)
    {
        Want = Feature->Clips[static_cast<int32>(Horse->Gait)];
        const float Rate = Riding::FBlend::PlayRate(Speed, AHorseRunner::GaitSpeed(Horse->Gait));
        const bool Backing = FVector::DotProduct(Velocity, Horse->GetActorForwardVector()) < -.3f * Speed;
        Phase = FMath::Frac(Phase + (Backing ? -Rate : Rate) * Delta / Want->GetPlayLength());
        if (Phase < 0)
            Phase += 1;
        Position = Phase * Want->GetPlayLength();
    }
    Clip = Want;
    Time = Position;
    Blend.Step(bFalling ? 4 : Want ? int32(Horse->Gait) : 5, Delta, Time, Height);
    Feel(*Horse, Delta, bFalling, Speed);
    const float Feet = Horse->GetCapsuleComponent()->GetUnscaledCapsuleHalfHeight();
    SetRelativeLocation(FVector(0, 0, -Feet - Blend.Offset() * GetRelativeScale3D().Z));
    if (auto* Anim = Cast<UNaqeebAnim>(GetAnimInstance()))
    {
        auto& Pose = Anim->Pose;
        for (int32 I = 0; I < 5; ++I)
        {
            Pose.Clips[I] = Feature->Clips[I];
            Pose.Times[I] = I == 4 ? Blend.JumpTime : Phase * Pose.Clips[I]->GetPlayLength();
        }
        FMemory::Memcpy(Pose.Weights, Blend.Weights, sizeof(Pose.Weights));
        Pose.TailSwing = Swing.Value;
        Pose.TailLift = Lift + Cue;
        Pose.HeadSpin = HeadSpin;
        Pose.Turns.Reset();
        // Steer the poll ahead of the chest while the body catches up.
        if (Horse->IsLocallyControlled() && Horse->RidingInput.Facing && !HeadSpin)
        {
            const double Lead = FMath::FindDeltaAngleDegrees(Horse->GetActorRotation().Yaw, Horse->GetControlRotation().Yaw);
            const double Angle = FMath::Clamp(Lead * .35, -18., 18.);
            Pose.Turns.Add({TEXT("Neck"), FQuat(FVector::UpVector, FMath::DegreesToRadians(Angle * .4))});
            Pose.Turns.Add({TEXT("Head"), FQuat(FVector::UpVector, FMath::DegreesToRadians(Angle * .6))});
        }
        if (!bFalling && Speed > 1)
        {
            // Shift the diagonal pairs in opposition, blending with the authored
            // stride for oblique travel. Apply at the shoulder and hip.
            const float Side = FVector::DotProduct(Velocity, Horse->GetActorRightVector()) / Speed;
            const float SwingAngle = .14f * Side * FMath::Sin(Phase * 2 * UE_PI);
            const FQuat Step(FVector::ForwardVector, SwingAngle);
            Pose.Turns.Add({TEXT("UpperArm_L"), Step});
            Pose.Turns.Add({TEXT("UpperArm_R"), Step.Inverse()});
            Pose.Turns.Add({TEXT("Thigh_L"), Step.Inverse()});
            Pose.Turns.Add({TEXT("Thigh_R"), Step});
        }
        for (const auto& Slice : Turns)
            Pose.Turns.Append(Slice.Value);
    }
    Super::TickComponent(Delta, TickType, Tick);
}

void UNaqeebMesh::SetTurns(FName Slice, const std::vector<lowpoly::BoneTurn>& Bones)
{
    const USkeletalMesh* Model = GetSkeletalMeshAsset();
    if (Bones.empty() || !Model)
    {
        Turns.Remove(Slice);
        return;
    }
    TArray<FNaqeebBoneTurn>& List = Turns.FindOrAdd(Slice);
    List.Reset();
    for (const lowpoly::BoneTurn& Bone : Bones)
        List.Add({Model->GetRefSkeleton().GetBoneName(Bone.joint), LowPolyMesh::ToUnreal(Bone.turn), LowPolyMesh::ToUnreal(Bone.shift), float(Bone.still)});
}

std::vector<lowpoly::Joint> UNaqeebMesh::RestJoints(const USkeletalMesh& Model)
{
    const FReferenceSkeleton& Skeleton = Model.GetRefSkeleton();
    std::vector<lowpoly::Joint> Joints;
    TArray<FTransform> Placed;
    for (int32 I = 0; I < Skeleton.GetNum(); ++I)
    {
        const int32 Parent = Skeleton.GetParentIndex(I);
        const FTransform& Local = Skeleton.GetRefBonePose()[I];
        const FTransform At = Parent == INDEX_NONE ? Local : Local * Placed[Parent];
        Placed.Add(At);
        const FVector Where = At.GetLocation();
        Joints.push_back({TCHAR_TO_UTF8(*Skeleton.GetBoneName(I).ToString()), Parent, {Where.X, Where.Y, Where.Z}});
    }
    return Joints;
}

void UNaqeebMesh::Feel(AHorseRunner& Horse, float Delta, bool bFalling, float Speed)
{
    const auto* Movement = Horse.GetCharacterMovement();
    const double Yaw = Horse.GetActorRotation().Yaw;
    const double Turn = FMath::FindDeltaAngleDegrees(Follow.LastYaw, Yaw);
    const bool Reduced = Riding::ReducedMotion();
    const bool Cut = Follow.Step(Horse.GetActorLocation(), Yaw, Delta, Reduced);
    if (Cut)
    {
        Swing = {};
        Impact = {};
        Impact.Air = bFalling;
        Roll = Pitch = Lift = Cue = 0;
        Fov = 90;
    }
    const float YawRate = Cut ? 0 : Turn / FMath::Max(Delta, 1.e-5f);
    const float Pace = FMath::Clamp(Speed / AHorseRunner::GaitSpeed(EHorseGait::Gallop), 0.f, 1.f);
    Roll = Riding::Ease(Roll, bFalling ? 0 : FMath::Clamp(YawRate * Pace * .1f, -13.f, 13.f), 5, Delta);
    float Ground = 0;
    if (!bFalling && Movement->CurrentFloor.IsWalkableFloor())
    {
        const float Rise = FVector::DotProduct(Movement->CurrentFloor.HitResult.ImpactNormal, Horse.GetActorForwardVector());
        Ground = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(Rise, -1.f, 1.f)));
    }
    Pitch = Riding::Ease(Pitch, Ground, 6, Delta);
    Impact.Step(Delta, bFalling, Horse.GetVelocity().Z, bTookOff && !Cut);
    bTookOff = false;
    const float Squash = Impact.Squash.Value;
    SetRelativeScale3D(FVector(1 - Squash * .5f, 1 - Squash * .5f, 1 + Squash));
    const FQuat Lean = FQuat(FVector::ForwardVector, FMath::DegreesToRadians(-Roll)) *
                       FQuat(FVector::RightVector, FMath::DegreesToRadians(Pitch));
    SetRelativeRotation(Lean * FRotator(0, 180, 0).Quaternion());

    // A single swish on returning to idle, then leave the tail at exact rest.
    if (!Cut && bMoving && Speed <= 1 && !bFalling)
        Swing.Velocity = 110;
    bMoving = Speed > 1;
    Swing.Step(Delta, FMath::Clamp(-YawRate * .12f, -25.f, 25.f), 60, 8);
    const float Bounce = 5 * Pace * FMath::Sin(Phase * 4 * UE_PI);
    Lift = Riding::Ease(Lift, bFalling ? 26 : 22 * Pace * Pace + Bounce, 4, Delta);
    if (!GaitCues.IsEmpty())
    {
        Cue = Riding::GaitLift(GaitCues[0]);
        GaitCues.RemoveAt(0);
    }
    else
        Cue = Riding::GaitCue(LastGait, int32(Horse.Gait), Cue, Delta);
    LastGait = int32(Horse.Gait);

    if (!Horse.IsLocallyControlled())
        return;
    Fov = Reduced ? 90 : Riding::Ease(Fov, 90 + 9 * FMath::SmoothStep(.55f, 1.f, Pace), 2.5f, Delta);
    if (auto* Camera = Horse.FindComponentByClass<UCameraComponent>())
        Camera->SetFieldOfView(Fov);

    PositionCamera(Horse, Follow, Reduced ? 0 : Impact.Dip.Value, Delta);
}

void UNaqeebMesh::PositionCamera(AHorseRunner& Horse, Riding::FFollow& State, float Dip, float Delta)
{
    auto* Boom = Horse.GetBoom();
    const auto& Input = Horse.RidingInput;
    const bool Eyes = Input.Mouse && Input.View == FRidingInput::EView::Eyes;
    const bool Front = Input.Mouse && Input.View == FRidingInput::EView::Front;
    Boom->TargetArmLength = Input.Mouse ? Input.Distance : 570;
    if (Input.Mouse)
    {
        const double Heading = Input.Facing ? Horse.GetControlRotation().Yaw : Horse.GetActorRotation().Yaw;
        const float Tilt = Eyes ? FMath::Clamp(Input.Pitch + 9.f, -65.f, 65.f) : Input.Pitch;
        Boom->SetWorldRotation(FRotator(Tilt, Heading + Input.Orbit + (Front ? 180 : 0), 0));
    }
    else
        Boom->SetRelativeRotation(FRotator(-16, 28 + State.YawOffset, 0));
    const FQuat Rotation = Boom->GetComponentQuat();
    State.UpdateLead(Horse.GetVelocity(), Rotation.GetForwardVector(), Delta, !Eyes && !Front);
    FVector Origin = Boom->GetComponentLocation() + Boom->TargetOffset;
    const FVector Pivot = Origin;
    const FVector Arm = -Rotation.GetForwardVector() * Boom->TargetArmLength;
    // Keep the eye above the poll, independent of head bob and spin tricks.
    // Sweep up from the same safe pivot even under overhanging branches.
    // At close zoom, lateral lag can push the horse out of frame.
    const float LagScale = Input.Mouse ? FMath::Clamp(Input.Distance / 570.f, .4f, 1.f) : 1.f;
    const FVector Ray = Eyes ? Horse.GetActorForwardVector() * 22 + FVector(0, 0, 134)
                             : Arm + (State.Offset + State.Lead) * LagScale + FVector(0, 0, Dip);
    if (!Eyes)
    {
        // When looking up, the backward arm points toward the ground. Raise
        // the pivot enough to keep a useful chase distance, but sweep that
        // lift too so it cannot move through a low ceiling.
        const float PivotHeight = Horse.GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + Boom->TargetOffset.Z;
        const float Allowance = FMath::Max(0.f, PivotHeight - Boom->ProbeSize - 25.f);
        const float Wanted = FMath::Clamp(float(-Ray.Z) - Allowance, 0.f, 600.f);
        State.CameraLift = Wanted > State.CameraLift ? Wanted : Riding::Ease(State.CameraLift, Wanted, 9, Delta);
        if (State.CameraLift > 0)
        {
            FHitResult Up;
            Horse.GetWorld()->SweepSingleByChannel(Up, Origin, Origin + FVector(0, 0, State.CameraLift), FQuat::Identity,
                ECC_Camera, FCollisionShape::MakeSphere(Boom->ProbeSize), FCollisionQueryParams(SCENE_QUERY_STAT(RidingCameraLift), true, &Horse));
            Origin.Z += State.CameraLift * (Up.bBlockingHit ? Up.Time : 1.f);
        }
    }
    // A wider sweep anticipates the edge of a trunk or a cabin. Never
    // interpolate through the inner safety sphere, even on a camera cut.
    auto Sweep = [&](float Radius)
    {
        FHitResult Hit;
        Horse.GetWorld()->SweepSingleByChannel(Hit, Origin, Origin + Ray, FQuat::Identity, ECC_Camera,
            FCollisionShape::MakeSphere(Radius), FCollisionQueryParams(SCENE_QUERY_STAT(RidingCamera), true, &Horse));
        return Hit;
    };
    FHitResult Safe = Sweep(Boom->ProbeSize);
    // Camera-only scenery can enclose the pivot. Resolve the sphere first,
    // then check the entire displaced path again, including on a cut.
    for (int I = 0; I < 4 && Safe.bStartPenetrating; ++I)
    {
        Origin += Safe.Normal * (Safe.PenetrationDepth + .1);
        Safe = Sweep(Boom->ProbeSize);
    }
    const float Approach = Eyes ? 1.f : FMath::Max(.25f, Sweep(Boom->ProbeSize + 75).Time);
    const float Reach = Eyes ? Safe.Time : State.Limit(Safe.Time, Delta, Approach);
    Boom->SocketOffset = Rotation.UnrotateVector(Origin - Pivot + Ray * Reach - Arm);
}
