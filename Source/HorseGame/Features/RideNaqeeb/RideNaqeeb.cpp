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
#include "Foundation/HorseWeight.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/SpringArmComponent.h"
#include "Materials/MaterialInterface.h"
#include "Pasture.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
constexpr float BoomHeight = 38;

lowpoly::Vec RidePlain(const FVector& V) { return {V.X, V.Y, V.Z}; }

// Which part of the body another slice is posing.
enum class EPart : uint8 { Trunk, Leg, Head, Other };
EPart PartOf(FName Bone)
{
    static const TMap<FName, EPart> Parts = [] {
        TMap<FName, EPart> All;
        for (int32 I = 0; I < ride::kBones; ++I)
            All.Add(FName(ANSI_TO_TCHAR(ride::kName[I])),
                    I <= ride::Chest ? EPart::Trunk
                    : I <= ride::EarR ? EPart::Head
                    : I >= ride::Tail1 && I <= ride::Tail5 ? EPart::Other
                                                           : EPart::Leg);
        return All;
    }();
    const EPart* Part = Parts.Find(Bone);
    return Part ? *Part : EPart::Other;
}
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
    // The horse works up to the chosen gait through the strides its speed calls for.
    Stride = !bFalling && Speed > 1 ? ride::strideFor(Speed, int32(Horse->Gait), Stride, -Carriage.decel) : -1;
    StrideRate = 0;
    if (Stride >= 0)
    {
        Want = Feature->Clips[Stride];
        const float Rate = Riding::FBlend::PlayRate(Speed, AHorseRunner::GaitSpeed(EHorseGait(Stride)));
        const bool Backing = FVector::DotProduct(Velocity, Horse->GetActorForwardVector()) < -.3f * Speed;
        StrideRate = Backing ? -Rate : Rate;
        Phase = FMath::Frac(Phase + StrideRate * Delta / Want->GetPlayLength());
        if (Phase < 0)
            Phase += 1;
        Position = Phase * Want->GetPlayLength();
    }
    Clip = Want;
    Time = Position;
    // A braking horse stops striding. Its hooves catch the weight from the standing pose instead.
    Blend.Step(bFalling ? 4 : Want && !Carriage.braking ? Stride : 5, Delta, Time, Height);
    Feel(*Horse, Delta, bFalling, Speed);
    const float Feet = Horse->GetCapsuleComponent()->GetUnscaledCapsuleHalfHeight();
    SetRelativeLocation(FVector(0, 0, -Feet - Blend.Offset() * GetRelativeScale3D().Z));
    Carry(*Horse, Delta, bFalling);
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
        Pose.Moment = Moment;
        Pose.bRide = true;
        Pose.bCut = bCut;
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
    const double Yaw = Horse.GetActorRotation().Yaw;
    const double Turn = FMath::FindDeltaAngleDegrees(Follow.LastYaw, Yaw);
    const bool Reduced = Riding::ReducedMotion();
    const bool Cut = Follow.Step(Horse.GetActorLocation(), Yaw, Delta, Reduced);
    if (Cut)
    {
        Swing = {};
        Impact = {};
        Impact.Air = bFalling;
        Lift = Cue = 0;
        Fov = 90;
    }
    const float YawRate = Cut ? 0 : Turn / FMath::Max(Delta, 1.e-5f);
    const float Pace = FMath::Clamp(Speed / AHorseRunner::GaitSpeed(EHorseGait::Gallop), 0.f, 1.f);
    // The body feels the ride from where the mesh really is, smoothed for horses on other machines.
    bCut = Cut;
    if (Cut)
    {
        Body.reset();
        Rise = Cross = 0;
    }
    else if (Impact.Air && !bFalling)
        Body.land(FMath::Max(Impact.FallSpeed, 200.f));
    Impact.Step(Delta, bFalling, Horse.GetVelocity().Z, bTookOff && !Cut);
    bTookOff = false;
    const float Squash = Impact.Squash.Value;
    SetRelativeScale3D(FVector(1 - Squash * .5f, 1 - Squash * .5f, 1 + Squash));

    // A single swish on returning to idle, then leave the tail at exact rest.
    if (!Cut && bMoving && Speed <= 1 && !bFalling)
        Swing.Velocity = 110;
    bMoving = Speed > 1;
    Swing.Step(Delta, FMath::Clamp(-YawRate * .12f, -25.f, 25.f), 60, 8);
    // The air streams the tail out behind a gallop, so only a jump raises it further.
    Lift = Riding::Ease(Lift, bFalling ? 12 : 0, 4, Delta);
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

const std::array<ride::Hoof, ride::kLegs>& UNaqeebMesh::GetHooves() const
{
    static const std::array<ride::Hoof, ride::kLegs> None{};
    const auto* Anim = Cast<UNaqeebAnim>(GetAnimInstance());
    return Anim ? Anim->Hooves : None;
}

// The ground under a hoof. A ledge or another horse is no footing, so the hoof keeps to the slope.
ride::Ground UNaqeebMesh::FindGround(const AHorseRunner& Horse, const lowpoly::Vec& Near, double Feet) const
{
    const FVector Ahead = Horse.GetActorForwardVector(), Right = Horse.GetActorRightVector();
    const FVector Out = FVector(Near.x, Near.y, Feet) - FVector(GetComponentLocation().X, GetComponentLocation().Y, Feet);
    const double Slope = FMath::Tan(FMath::DegreesToRadians(Rise)), Tilt = FMath::Tan(FMath::DegreesToRadians(Cross));
    const double Expected = Feet + (Out | Ahead) * Slope - (Out | Right) * Tilt;
    constexpr double Reach = 28;
    const FVector At(Near.x, Near.y, Expected);
    FHitResult Hit;
    FCollisionQueryParams Params(SCENE_QUERY_STAT(NaqeebHoof), false, &Horse);
    const bool bHit = GetWorld()->LineTraceSingleByChannel(Hit, At + FVector(0, 0, 60), At - FVector(0, 0, 60), ECC_Pawn, Params);
    const bool bFooting = bHit && !Hit.bStartPenetrating && Hit.ImpactNormal.Z > .55 && !Cast<APawn>(Hit.GetActor()) &&
                          FMath::Abs(Hit.ImpactPoint.Z - Expected) < Reach;
    if (bFooting)
        return {RidePlain(Hit.ImpactPoint), RidePlain(Hit.ImpactNormal), true};
    const FVector Normal = (FVector::UpVector - Ahead * Slope + Right * Tilt).GetSafeNormal();
    return {RidePlain(At), RidePlain(Normal), true};
}

void UNaqeebMesh::Notice(const FVector& At, float Strength)
{
    if (Strength <= FMath::Max(.05f, Alarm * .8f))
        return;
    Heard = At;
    Alarm = FMath::Min(Strength, 1.f);
    Heeding = .7f + .9f * Alarm;
}

// Works out how the horse carries its weight this frame. NaqeebAnim poses the bones from it.
void UNaqeebMesh::Carry(AHorseRunner& Horse, float Delta, bool bFalling)
{
    const FTransform& Place = GetComponentTransform();
    const FVector Ahead = -Place.GetUnitAxis(EAxis::X), Right = -Place.GetUnitAxis(EAxis::Y);
    const FVector Velocity = Horse.GetVelocity();
    const float Speed = Velocity.Size2D();

    ride::Ride Feels;
    Feels.dt = Delta;
    Feels.velocity = RidePlain(Velocity);
    Feels.yaw = Ahead.Rotation().Yaw;
    Feels.air = bFalling;
    Feels.relayed = !Horse.IsLocallyControlled();
    if (Horse.IsLocallyControlled() && Horse.RidingInput.Facing)
        Feels.look = FMath::FindDeltaAngleDegrees(Horse.GetActorRotation().Yaw, Horse.GetControlRotation().Yaw);
    Feels.rise = Rise;
    Feels.cross = Cross;
    Feels.top = AHorseRunner::GaitSpeed(EHorseGait::Gallop);
    const auto* State = GetWorld()->GetGameState();
    Feels.clock = State ? State->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds();
    const auto* Player = Horse.GetPlayerState();
    Feels.seed = Player ? uint32(Player->GetPlayerId()) : 0;

    // Another slice may hold the head, the legs or the whole body.
    bool bHead = !FMath::IsNearlyZero(HeadSpin), bBody = false;
    for (const auto& Slice : Turns)
        for (const FNaqeebBoneTurn& Bone : Slice.Value)
        {
            if (Bone.Still <= 0 && Bone.Shift.IsNearlyZero(.01) && Bone.Turn.IsIdentity(.002))
                continue;
            const EPart Part = PartOf(Bone.Bone);
            bHead |= Part == EPart::Head;
            bBody |= Part == EPart::Trunk || Part == EPart::Leg || Bone.Still > 0;
        }
    HeadFree = Riding::Ease(HeadFree, bHead ? 0 : 1, 5, Delta);
    Feels.free = HeadFree;
    if ((Heeding -= Delta) <= 0)
        Alarm = Riding::Ease(Alarm, 0, 2.5f, Delta);
    Feels.alarm = Alarm;
    if (Alarm > .01f)
        Feels.heard = FMath::FindDeltaAngleDegrees(Ahead.Rotation().Yaw, (Heard - Place.GetLocation()).Rotation().Yaw);
    Carriage = Body.step(Feels);

    Moment.carriage = Carriage;
    Moment.wind = RidePlain(Wind);
    Moment.clock = Feels.clock;
    Moment.lift = Lift + Cue;
    Moment.swing = Swing.Value;
    Moment.body = bBody ? 0 : 1;
    ride::Footing& Footing = Moment.footing;
    Footing.dt = Delta;
    Footing.frame = {RidePlain(Place.GetLocation()), {Place.GetRotation().X, Place.GetRotation().Y, Place.GetRotation().Z, Place.GetRotation().W}, RidePlain(Place.GetScale3D())};
    Footing.velocity = RidePlain(Velocity);
    Footing.yawRate = Carriage.yawRate;
    Footing.stopping = horse::stopping(Speed);
    Footing.air = bFalling;
    Footing.deep += (Deep - Footing.deep) * (1 - FMath::Exp(-7 * Delta));
    Footing.lent = bBody;
    Footing.stride = Speed > 30 && !Carriage.braking;
    if (Stride >= 0)
    {
        Footing.clipSpeed = StrideRate * AHorseRunner::GaitSpeed(EHorseGait(Stride));
        Footing.stance = FMath::Min(.8, ride::kStance[Stride] * Feature->Clips[Stride]->GetPlayLength() / FMath::Max(FMath::Abs(StrideRate), .05f));
    }

    const std::array<ride::Hoof, ride::kLegs>& Hooves = GetHooves();
    double High[2] = {}, Along[2] = {};
    FVector Normal = FVector::ZeroVector;
    for (int32 I = 0; I < ride::kLegs; ++I)
    {
        ride::Ground& Ground = Footing.ground[I];
        const lowpoly::Vec Next = Hooves[I].next;
        const FVector Near = FVector(Next.x, Next.y, Next.z);
        const bool bKnown = !bCut && !bFalling && FVector::DistSquared2D(Near, Place.GetLocation()) < FMath::Square(260.);
        Ground = bKnown ? FindGround(Horse, Next, Place.GetLocation().Z) : ride::Ground{};
        if (!bKnown)
            continue;
        High[I / 2] += Ground.at.z * .5;
        Along[I / 2] += ((Near - Place.GetLocation()) | Ahead) * .5;
        Normal += FVector(Ground.normal.x, Ground.normal.y, Ground.normal.z);
    }
    // The body follows the slope between the fore and hind hooves.
    if (!Normal.IsNearlyZero())
    {
        const double Length = Along[0] - Along[1];
        const FVector Up = Normal.GetSafeNormal();
        const double Facing = -(Up | Ahead) / FMath::Max(Up.Z, .2), Measured = Length > 40 ? (High[0] - High[1]) / Length : Facing;
        Rise = FMath::RadiansToDegrees(FMath::Atan(FMath::Clamp(FMath::Lerp(Facing, Measured, .7), -.9, .9)));
        Cross = FMath::RadiansToDegrees(FMath::Atan(FMath::Clamp((Up | Right) / FMath::Max(Up.Z, .2), -.6, .6)));
    }
    else
        Rise = Cross = 0;
}

// A tree across the view would push the eye into his tail. Lean round it or under it
// instead, starting before he gets there, and come back once the way is clear.
void UNaqeebMesh::LeanCamera(AHorseRunner& Horse, Riding::FFollow& State, float Delta)
{
    auto* Boom = Horse.GetBoom();
    const FRotator Level = Boom->GetComponentRotation();
    const float Arm = Boom->TargetArmLength, Low = FMath::Max(-2.f, float(Level.Pitch));
    const float Cramped = Arm * .75f;
    if (Arm < 240)
    {
        State.Lean = State.Want = FVector2f::ZeroVector;
        return;
    }
    const FVector Pivot = Boom->GetComponentLocation() + Boom->TargetOffset;
    auto View = [&](FVector2f Lean) { return FRotator(FMath::Lerp(float(Level.Pitch), Low, Lean.Y), Level.Yaw + Lean.X, 0); };
    auto Room = [&](FVector2f Lean)
    {
        float Least = Arm;
        for (const float Ahead : {0.f, .35f, .7f})
        {
            const FVector From = Pivot + Horse.GetVelocity() * Ahead - FVector(0, 0, State.LeanDrop * Lean.Y);
            FHitResult Hit;
            Horse.GetWorld()->SweepSingleByChannel(Hit, From, From - View(Lean).Vector() * Arm, FQuat::Identity, ECC_Camera,
                FCollisionShape::MakeSphere(Boom->ProbeSize + 20), FCollisionQueryParams(SCENE_QUERY_STAT(RidingCameraLean), true, &Horse));
            Least = FMath::Min(Least, Hit.Time * Arm);
        }
        return Least;
    };
    State.LeanHold -= Delta;
    if (Room(FVector2f::ZeroVector) >= Cramped)
    {
        if (State.LeanHold <= 0)
            State.Want = FVector2f::ZeroVector;
    }
    else
    {
        State.LeanHold = .4f;
        const float Now = Room(State.Want);
        if (Now < Cramped)
        {
            // The smallest lean that opens up the most room.
            auto Worth = [](float Free, FVector2f Lean) { return Free - 1.6f * FMath::Abs(Lean.X) - 25 * Lean.Y; };
            float Best = Worth(Now, State.Want) + 60;
            for (const float Down : {0.f, 1.f})
                for (const float Side : {0.f, 20.f, -20.f, 40.f, -40.f})
                    if (const FVector2f Try(Side, Down); Worth(Arm, Try) > Best)
                        if (const float Free = Worth(Room(Try), Try); Free > Best)
                            Best = Free, State.Want = Try;
        }
    }
    const bool bBack = State.Want.IsZero();
    State.Lean.X = Riding::Ease(State.Lean.X, State.Want.X, bBack ? 1.8f : 5.f, Delta);
    State.Lean.Y = Riding::Ease(State.Lean.Y, State.Want.Y, bBack ? 1.8f : 6.f, Delta);
    if (State.Lean.GetAbsMax() > .001f)
        Boom->SetWorldRotation(View(State.Lean));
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
    if (!Eyes)
        LeanCamera(Horse, State, Delta);
    const FQuat Rotation = Boom->GetComponentQuat();
    State.UpdateLead(Horse.GetVelocity(), Rotation.GetForwardVector(), Delta, !Eyes && !Front);
    const FVector Pivot = Boom->GetComponentLocation() + Boom->TargetOffset;
    FVector Origin = Pivot - FVector(0, 0, Eyes ? 0 : State.LeanDrop * State.Lean.Y);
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
    // Under the branches the ground itself is that close, so there it looks less far around.
    const float Approach = Eyes ? 1.f : FMath::Max(.25f, Sweep(Boom->ProbeSize + 75 - 60 * State.Lean.Y).Time);
    const float Reach = Eyes ? Safe.Time : State.Limit(Safe.Time, Delta, Approach);
    FVector Eye = Origin + Ray * Reach;
    if (!Eyes)
    {
        // Close in, pass over his croup and never through it.
        const FVector Body = Horse.GetActorLocation();
        const float Close = 1 - FMath::SmoothStep(170.f, 300.f, float(FVector::Dist2D(Eye, Body)));
        const float Over = Close * FMath::Max(0., Body.Z + 118 - Eye.Z);
        if (Over > 1)
        {
            // The eye may rest against a wall. A slimmer probe slides up it.
            FHitResult Up;
            Horse.GetWorld()->SweepSingleByChannel(Up, Eye, Eye + FVector(0, 0, Over), FQuat::Identity, ECC_Camera,
                FCollisionShape::MakeSphere(Boom->ProbeSize - 2), FCollisionQueryParams(SCENE_QUERY_STAT(RidingCameraOver), true, &Horse));
            Eye.Z += Over * Up.Time;
        }
    }
    Boom->SocketOffset = Rotation.UnrotateVector(Eye - Pivot - Arm);
}
