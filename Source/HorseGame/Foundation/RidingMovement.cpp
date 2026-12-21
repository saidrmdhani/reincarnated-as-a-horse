#include "Foundation/RidingMovement.h"
#include "Pasture.h"
#include "Engine/World.h"

namespace
{
class FRidingMove final : public FSavedMove_Character
{
    using Super = FSavedMove_Character;
    uint8 Inputs = 0;
public:
    virtual void SetMoveFor(ACharacter* Character, float Delta, const FVector& Accel,
                            FNetworkPredictionData_Client_Character& Data) override
    {
        Super::SetMoveFor(Character, Delta, Accel, Data);
        const auto* Horse = CastChecked<AHorseRunner>(Character);
        const int8 Turn = CastChecked<URidingMovement>(Horse->GetCharacterMovement())->Steering;
        Inputs = horse::encodeInputs(horse::Gait(Horse->Gait), Turn);
    }
    virtual uint8 GetCompressedFlags() const override { return Super::GetCompressedFlags() | Inputs; }
};

class FRidingPrediction final : public FNetworkPredictionData_Client_Character
{
public:
    using FNetworkPredictionData_Client_Character::FNetworkPredictionData_Client_Character;
    virtual FSavedMovePtr AllocateNewMove() override { return FSavedMovePtr(new FRidingMove); }
};
}

static_assert(horse::kSteerLeft == FSavedMove_Character::FLAG_Custom_2 && horse::kSteerRight == FSavedMove_Character::FLAG_Custom_3 &&
              (horse::kGaitMask << horse::kGaitShift) == (FSavedMove_Character::FLAG_Custom_0 | FSavedMove_Character::FLAG_Custom_1),
              "horse::encodeInputs uses the four custom saved-move flags");

URidingMovement::URidingMovement()
{
    bTickBeforeOwner = false;
}

FNetworkPredictionData_Client* URidingMovement::GetPredictionData_Client() const
{
    if (!ClientPredictionData)
        const_cast<URidingMovement*>(this)->ClientPredictionData = new FRidingPrediction(*this);
    return ClientPredictionData;
}

void URidingMovement::UpdateFromCompressedFlags(uint8 Flags)
{
    Super::UpdateFromCompressedFlags(Flags);
    Steering = int8(horse::decodeSteering(Flags));
    CastChecked<AHorseRunner>(CharacterOwner)->RequestGait(EHorseGait(horse::decodeGait(Flags)));
}

void URidingMovement::ReplicateMoveToServer(float Delta, const FVector& Input)
{
    // The engine advances the timestamp by the whole frame but clamps the simulated
    // move. Split a hitch before prediction so the server replays the same travel.
    const float Limit = GetPredictionData_Client_Character()->MaxMoveDeltaTime * CharacterOwner->GetActorTimeDilation();
    const int32 Count = horse::hitchSplits(Delta, Limit);
    for (int32 I = 0; I < Count && HasValidData(); ++I)
        Super::ReplicateMoveToServer(Delta / Count, Input);
}

void URidingMovement::StartNewPhysics(float Delta, int32 Iterations)
{
    // Subdivide the outer move once. Unreal can change modes and spend the
    // remainder of a step in a nested call (particularly on landing).
    if (Iterations || (!IsMovingOnGround() && !IsFalling()))
        return Super::StartNewPhysics(Delta, Iterations);

    const FVector Input = Acceleration;
    const int32 Steps = horse::substeps(Delta);
    const float Dt = Delta / Steps;
    for (int32 I = 0; I < Steps && HasValidData(); ++I)
    {
        if (Steering && !Input.IsNearlyZero())
            Acceleration = FRotator(0, UpdatedComponent->GetComponentRotation().Yaw + Steering * double(horse::kSteerDeg), 0).Vector() * Input.Size();
        Super::StartNewPhysics(Dt, Iterations);
        if (HasValidData() && (IsMovingOnGround() || IsFalling()))
            Super::PhysicsRotation(Dt);
    }
    Acceleration = Input;
}

void URidingMovement::PhysicsRotation(float Delta)
{
    if (!IsMovingOnGround() && !IsFalling())
        Super::PhysicsRotation(Delta);
}

bool URidingMovement::MoveUpdatedComponentImpl(const FVector& Delta, const FQuat& Rotation, bool Sweep,
                                               FHitResult* Hit, ETeleportType Teleport)
{
    // PhysicsRotation requests an unswept pivot because the stock capsule is round.
    const bool Pivot = Delta.IsNearlyZero() && Teleport == ETeleportType::None;
    if ((!Sweep && !Pivot) || !UpdatedComponent || (Pivot && Rotation.Equals(UpdatedComponent->GetComponentQuat())))
        return Super::MoveUpdatedComponentImpl(Delta, Rotation, Sweep, Hit, Teleport);

    // The capsule handles floor, stairs and jump clearance. Sweep the long torso
    // above the 60 cm rail, plus the shorter stance of the legs below it.
    const FQuat Current = UpdatedComponent->GetComponentQuat();
    FCollisionQueryParams Query(SCENE_QUERY_STAT(HorseBody), true, GetOwner());
    FCollisionResponseParams Response;
    Response.CollisionResponse.SetAllChannels(ECR_Ignore);
    Response.CollisionResponse.SetResponse(ECC_WorldStatic, ECR_Block);
    Response.CollisionResponse.SetResponse(ECC_WorldDynamic, ECR_Block);
    struct FBodyPart
    {
        FVector Offset;
        FCollisionShape Shape;
    };
    // The parts and their sizes are horse::kBody (Foundation/HorseRules.h), shared with every probe.
    FBodyPart Parts[UE_ARRAY_COUNT(horse::kBody)];
    for (int32 I = 0; I < UE_ARRAY_COUNT(horse::kBody); ++I)
    {
        const horse::BodyPart& P = horse::kBody[I];
        Parts[I] = {{0, 0, P.offsetZ}, FCollisionShape::MakeBox(FVector{P.ex, P.ey, P.ez})};
    }
    FQuat Facing = Rotation;
    if (!Current.Equals(Rotation))
    {
        // Enclose every intermediate yaw, including arcs whose two endpoints
        // both clear a narrow post. A short pivot may back off a wall first.
        const double HalfAngle = .5 * Current.AngularDistance(Rotation);
        const FQuat Mid = FQuat::Slerp(Current, Rotation, .5);
        for (const FBodyPart& Part : Parts)
        {
            const FVector E = Part.Shape.GetBox();
            const horse::Extents2 Swept = horse::sweptExtents(E.X, E.Y, HalfAngle);
            const auto Bounds = FCollisionShape::MakeBox(FVector(Swept.x, Swept.y, E.Z));
            FVector Center = UpdatedComponent->GetComponentLocation() + Part.Offset;
            FHitResult Contact;
            if (GetWorld()->SweepSingleByChannel(Contact, Center, Center, Mid, ECC_Pawn, Bounds, Query, Response)
                && Contact.bStartPenetrating)
            {
                if (Pivot && HalfAngle < .02 && Contact.Normal.SizeSquared2D() > .5)
                {
                    const FVector Retreat = Contact.Normal.GetSafeNormal2D() * FMath::Min(4., Contact.PenetrationDepth + .1);
                    MoveUpdatedComponent(Retreat, Current, true);
                    Center = UpdatedComponent->GetComponentLocation() + Part.Offset;
                }
                if (GetWorld()->OverlapBlockingTestByChannel(Center, Mid, ECC_Pawn, Bounds, Query, Response))
                {
                    Facing = Current;
                    break;
                }
            }
        }
    }
    if (Delta.IsNearlyZero())
        return Super::MoveUpdatedComponentImpl(Delta, Facing, Sweep, Hit, Teleport);

    FHitResult First(1.f);
    const FVector Start = UpdatedComponent->GetComponentLocation();
    for (const FBodyPart& Part : Parts)
    {
        const FVector Center = Start + Part.Offset;
        FHitResult Body;
        if (GetWorld()->SweepSingleByChannel(Body, Center, Center + Delta, Facing, ECC_Pawn, Part.Shape, Query, Response)
            && Body.Normal.Z < GetWalkableFloorZ() && FVector::DotProduct(Body.Normal, Delta) < 0 && Body.Time < First.Time)
            First = Body;
    }
    const bool Moved = Super::MoveUpdatedComponentImpl(Delta * First.Time, Facing, Sweep, Hit, Teleport);
    // Return the proxy impact in capsule coordinates. Falling physics needs the
    // normal and remaining time to slide down a wall or stop under a beam.
    if (Hit && First.bBlockingHit)
    {
        if (Hit->bBlockingHit)
            Hit->Time *= First.Time;
        else if (IsFalling())
        {
            *Hit = First;
            Hit->Location = UpdatedComponent->GetComponentLocation();
            Hit->TraceStart = Start;
            Hit->TraceEnd = Start + Delta;
        }
    }
    return Moved;
}
