#include "Foundation/RidingMovement.h"
#include "Foundation/HorseWeight.h"
#include "Pasture.h"
#include "Engine/World.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
class FRidingMove final : public FSavedMove_Character
{
    using Super = FSavedMove_Character;
    uint8 Inputs = 0;
    float SavedCoyoteTime = 0.f;
    FRidingSpinPrediction SavedSpin;
public:
    uint8 SavedSpinRequest = 0;
    bool bSavedSpinEdge = false;
    bool bSavedSustainJump = false;
    bool bSavedSustainEligible = false;
    bool bSavedFreshJumpRequest = false;
    uint8 SavedJumpNumber = 0;
    virtual void Clear() override
    {
        Super::Clear();
        Inputs = SavedSpinRequest = SavedJumpNumber = 0;
        SavedCoyoteTime = 0;
        SavedSpin = {};
        bSavedSpinEdge = false;
        bSavedSustainJump = false;
        bSavedSustainEligible = false;
        bSavedFreshJumpRequest = false;
    }
    virtual void SetMoveFor(ACharacter* Character, float Delta, const FVector& Accel,
                            FNetworkPredictionData_Client_Character& Data) override
    {
        Super::SetMoveFor(Character, Delta, Accel, Data);
        const auto* Horse = CastChecked<AHorseRunner>(Character);
        auto* Move = CastChecked<URidingMovement>(Horse->GetCharacterMovement());
        bSavedSustainJump = Move->bSustainJump;
        bSavedSustainEligible = Move->bSustainEligible;
        bSavedFreshJumpRequest = Move->JumpRequest.Save(!!(Super::GetCompressedFlags() & FLAG_JumpPressed));
        SavedJumpNumber = Move->JumpNumber.Current;
        SavedCoyoteTime = Move->bCoyoteSnapshotPending ? Move->CoyoteBeforeJump : Move->CoyoteTimeLeft;
        Move->bCoyoteSnapshotPending = false;
        SavedSpin = {};
        Move->CaptureSpinPrediction.ExecuteIfBound(SavedSpin);
        SavedSpinRequest = Move->SpinRepeatTime > 0 ? Move->PendingSpinRequest : 0;
        bSavedSpinEdge = Move->bSpinEdgePending;
        Move->bSpinEdgePending = false;
        Move->SpinRepeatTime = FMath::Max(0.f, Move->SpinRepeatTime - Delta);
        const int8 Turn = Move->Steering;
        // Left + right is otherwise impossible. Use it for independent facing.
        Inputs = horse::encodeInputs(horse::Gait(Horse->Gait), Turn, Move->FaceController);
    }
    virtual uint8 GetCompressedFlags() const override { return Super::GetCompressedFlags() | Inputs; }
    virtual void PrepMoveFor(ACharacter* Character) override
    {
        Super::PrepMoveFor(Character);
        auto* Move = CastChecked<URidingMovement>(Character->GetCharacterMovement());
        Move->bReplayMoveHasFreshJumpRequest = bSavedFreshJumpRequest;
        Move->JumpNumber.Replay(SavedJumpNumber, bSavedFreshJumpRequest);
        Move->bSustainJump = bSavedSustainJump;
        Move->bSustainEligible = bSavedSustainEligible;
        Move->CoyoteTimeLeft = Move->IsFalling() ? SavedCoyoteTime : 0.f;
        if (SavedSpin.bValid)
            Move->RestoreSpinPrediction.ExecuteIfBound(SavedSpin);
        if (bSavedSpinEdge)
            Move->ReplaySpinMove.Broadcast(SavedSpinRequest);
    }
    virtual bool IsImportantMove(const FSavedMovePtr& LastAckedMove) const override
    {
        return SavedSpinRequest != 0 || Super::IsImportantMove(LastAckedMove);
    }
    virtual bool CanCombineWith(const FSavedMovePtr& Next, ACharacter* Character, float MaxDelta) const override
    {
        const auto* NextMove = static_cast<const FRidingMove*>(Next.Get());
        if (bSavedFreshJumpRequest || NextMove->bSavedFreshJumpRequest ||
            bSavedSustainJump != NextMove->bSavedSustainJump || bSavedSustainEligible != NextMove->bSavedSustainEligible ||
            SavedCoyoteTime > 0.f || NextMove->SavedCoyoteTime > 0.f || SavedSpinRequest || NextMove->SavedSpinRequest)
            return false;
        return Super::CanCombineWith(Next, Character, MaxDelta);
    }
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

void FRidingNetworkMove::ClientFillNetworkMoveData(const FSavedMove_Character& Move, ENetworkMoveType Type)
{
    FCharacterNetworkMoveData::ClientFillNetworkMoveData(Move, Type);
    SpinRequest = static_cast<const FRidingMove&>(Move).SavedSpinRequest;
    bSustainJump = static_cast<const FRidingMove&>(Move).bSavedSustainJump;
    JumpNumber = CompressedMoveFlags & FSavedMove_Character::FLAG_JumpPressed ? static_cast<const FRidingMove&>(Move).SavedJumpNumber : 0;
}

bool FRidingNetworkMove::Serialize(UCharacterMovementComponent& Movement, FArchive& Ar,
                                   UPackageMap* Map, ENetworkMoveType Type)
{
    const bool bBaseOk = FCharacterNetworkMoveData::Serialize(Movement, Ar, Map, Type);
    Ar.SerializeBits(&bSustainJump, 1);
    uint8 bHasSpin = SpinRequest != 0;
    Ar.SerializeBits(&bHasSpin, 1);
    if (bHasSpin)
        Ar << SpinRequest;
    else if (Ar.IsLoading())
        SpinRequest = 0;
    if (CompressedMoveFlags & FSavedMove_Character::FLAG_JumpPressed)
        Ar << JumpNumber;
    else if (Ar.IsLoading())
        JumpNumber = 0;
    return bBaseOk && !Ar.IsError();
}

FRidingMoveDataContainer::FRidingMoveDataContainer()
{
    NewMoveData = &Moves[0];
    PendingMoveData = &Moves[1];
    OldMoveData = &Moves[2];
}

URidingMovement::URidingMovement()
{
    bTickBeforeOwner = false;
    // Allow small midair corrections without cancelling the takeoff momentum.
    // Unreal still owns air acceleration and falling friction on every peer.
    AirControl = .12f;
    SetNetworkMoveDataContainer(MoveData);
}

uint8 URidingMovement::QueueSpinMove()
{
    if (++PendingSpinRequest == 0)
        ++PendingSpinRequest;
    bSpinEdgePending = true;
    SpinRepeatTime = .12f;
    return PendingSpinRequest;
}

void URidingMovement::ControlledCharacterMove(const FVector& InputVector, float DeltaSeconds)
{
    BeforeControlledMove.Broadcast();
    Super::ControlledCharacterMove(InputVector, DeltaSeconds);
}

bool URidingMovement::ClientUpdatePositionAfterServerUpdate()
{
    auto* Horse = Cast<AHorseRunner>(CharacterOwner);
    if (!Horse)
        return Super::ClientUpdatePositionAfterServerUpdate();
    // Saved moves must use their historical inputs while replaying. Once replay
    // is complete, restore the controls sampled for the new move this frame.
    const EHorseGait CurrentGait = Horse->Gait;
    const int8 CurrentSteering = Steering;
    const bool CurrentFacing = FaceController;
    const bool CurrentSustain = bSustainJump;
    const uint8 CurrentJump = JumpNumber.Current;
    if (GetPredictionData_Client_Character()->bUpdatePosition)
        CorrectionReplayObserved.Broadcast();
    const bool Replayed = Super::ClientUpdatePositionAfterServerUpdate();
    Horse->RequestGait(CurrentGait);
    Steering = CurrentSteering;
    FaceController = CurrentFacing;
    bSustainJump = CurrentSustain;
    JumpNumber.Current = CurrentJump;
    return Replayed;
}

void URidingMovement::ReplayPendingCorrection()
{
    // The movement tick would do this later in the frame; it finds nothing left to replay.
    if (CharacterOwner && CharacterOwner->GetLocalRole() == ROLE_AutonomousProxy && HasPredictionData_Client() &&
        GetPredictionData_Client_Character()->bUpdatePosition)
        ClientUpdatePositionAfterServerUpdate();
}

void URidingMovement::ClientAdjustPosition_Implementation(float TimeStamp, FVector NewLoc, FVector NewVel,
    FMovementBaseInterfaceData* NewBase, FName NewBaseBoneName, bool bHasBase,
    bool bBaseRelativePosition, uint8 ServerMovementMode, TOptional<FRotator> OptionalRotation)
{
    // The engine applies the server's mode before marking saved-move replay.
    // That mode change is not itself a physical departure from a ledge.
    TGuardValue<bool> Guard(bApplyingClientAdjustment, true);
    if (HasPredictionData_Client())
    {
        const auto* Data = GetPredictionData_Client_Character();
        for (int32 I = 0, Last = Data->GetSavedMoveIndex(TimeStamp); I <= Last; ++I)
            if (Data->SavedMoves[I]->GetCompressedFlags() & FSavedMove_Character::FLAG_JumpPressed)
                JumpNumber.Answered(static_cast<const FRidingMove*>(Data->SavedMoves[I].Get())->SavedJumpNumber, NewVel.Z > 0);
    }
    Super::ClientAdjustPosition_Implementation(TimeStamp, NewLoc, NewVel, NewBase, NewBaseBoneName,
                                               bHasBase, bBaseRelativePosition, ServerMovementMode, OptionalRotation);
}

void URidingMovement::OnMovementModeChanged(EMovementMode Previous, uint8 PreviousCustom)
{
    const bool WalkedOff = !bApplyingClientAdjustment && (Previous == MOVE_Walking || Previous == MOVE_NavWalking) &&
        IsFalling() && CharacterOwner && !CharacterOwner->bPressedJump && Velocity.Z <= 0.f;
    CoyoteTimeLeft = WalkedOff ? CoyoteWindow : 0.f;
    if (!IsFalling())
    {
        bCoyoteSnapshotPending = false;
        bSustainEligible = false;
    }
    Super::OnMovementModeChanged(Previous, PreviousCustom);
}

bool URidingMovement::DoJump(bool bReplayingMoves, float DeltaTime)
{
    if (!JumpNumber.CanJump())
        return false;
    const bool WasCoyote = CanUseCoyoteJump();
    const float BeforeJump = CoyoteTimeLeft;
    const bool Jumped = Super::DoJump(bReplayingMoves, DeltaTime);
    if (Jumped)
    {
        JumpNumber.TookOff();
        bSustainEligible = true;
    }
    if (Jumped && WasCoyote)
    {
        if (!bReplayingMoves)
        {
            CoyoteBeforeJump = BeforeJump;
            bCoyoteSnapshotPending = true;
        }
        CoyoteTimeLeft = 0.f;
        CastChecked<AHorseRunner>(CharacterOwner)->CoyoteJumped.Broadcast();
    }
    return Jumped;
}

float URidingMovement::GetMaxAcceleration() const
{
    // Gait is part of each saved move, so prediction and server replay use the
    // same limit. Leave falling acceleration to the engine's air-control rules.
    if (!IsMovingOnGround())
        return Super::GetMaxAcceleration();
    const auto* Horse = Cast<AHorseRunner>(CharacterOwner);
    if (!Horse)
        return Super::GetMaxAcceleration();
    constexpr float Scale[] = {0.80f, 0.86f, 0.93f, 1.0f};
    const uint8 Gait = FMath::Min<uint8>(static_cast<uint8>(Horse->Gait), UE_ARRAY_COUNT(Scale) - 1);
    return Super::GetMaxAcceleration() * Scale[Gait];
}

float URidingMovement::Rise(const FVector& Along) const
{
    if (!CurrentFloor.IsWalkableFloor())
        return 0;
    return horse::climb(float(FVector::DotProduct(CurrentFloor.HitResult.ImpactNormal, Along.GetSafeNormal())));
}

float URidingMovement::GetMaxSpeed() const
{
    const float Level = Super::GetMaxSpeed();
    return IsMovingOnGround() && !Velocity.IsNearlyZero() ? Level * horse::climbSpeed(Rise(Velocity)) : Level;
}

void URidingMovement::CalcVelocity(float Dt, float Friction, bool bFluid, float BrakingDeceleration)
{
    if (!IsMovingOnGround() || bFluid)
        return Super::CalcVelocity(Dt, Friction, bFluid, BrakingDeceleration);
    // The input scales the push once per move. The horse's own limits apply at each substep's speed.
    const FVector Asked = Acceleration;
    const float Speed = Velocity.Size();
    const float Along = Asked.IsNearlyZero() ? 0.f : float(FVector::DotProduct(Asked.GetSafeNormal(), Velocity.GetSafeNormal()));
    bReinedBack = horse::opposes(Along, Speed);
    Acceleration = bReinedBack ? FVector::ZeroVector : Asked * horse::push(Speed, Rise(Asked), float(Asked.Size()), Dt);
    Super::CalcVelocity(Dt, horse::steady(Friction, Dt), bFluid, BrakingDeceleration);
    Acceleration = Asked;
    bReinedBack = false;
}

void URidingMovement::ApplyVelocityBraking(float Dt, float Friction, float BrakingDeceleration)
{
    if (!IsMovingOnGround())
        return Super::ApplyVelocityBraking(Dt, Friction, BrakingDeceleration);
    if (Velocity.IsZero() || !HasValidData() || HasAnimRootMotion() || Dt < MIN_TICK_TIME)
        return;
    const float Speed = Velocity.Size();
    Velocity *= horse::slowed(Speed, Dt, Rise(Velocity), bReinedBack) / Speed;
}

FNetworkPredictionData_Client* URidingMovement::GetPredictionData_Client() const
{
    if (!ClientPredictionData)
        const_cast<URidingMovement*>(this)->ClientPredictionData = new FRidingPrediction(*this);
    return ClientPredictionData;
}

void URidingMovement::UpdateFromCompressedFlags(uint8 Flags)
{
    // Internal forgiveness retries carry the same engine bit as a real input.
    // Do not turn those retries into a new jump after an early landing
    // correction; fresh direct inputs still get re-evaluated on replay.
    if (CharacterOwner && CharacterOwner->bClientUpdating && !bReplayMoveHasFreshJumpRequest)
        Flags &= ~FSavedMove_Character::FLAG_JumpPressed;
    Super::UpdateFromCompressedFlags(Flags);
    FaceController = horse::decodeFaceController(Flags);
    Steering = int8(horse::decodeSteering(Flags));
    CastChecked<AHorseRunner>(CharacterOwner)->RequestGait(EHorseGait(horse::decodeGait(Flags)));
    if (CharacterOwner->HasAuthority())
        if (const auto* Data = static_cast<const FRidingNetworkMove*>(GetCurrentNetworkMoveData()))
        {
            ServerMoveObserved.Broadcast(Data->TimeStamp, Flags);
            bSustainJump = Data->bSustainJump != 0;
            JumpNumber.Current = Data->JumpNumber;
            if (Data->SpinRequest)
                ServerSpinMove.Broadcast(Data->SpinRequest);
        }
}

void URidingMovement::CallServerMovePacked(const FSavedMove_Character* NewMove,
                                            const FSavedMove_Character* PendingMove,
                                            const FSavedMove_Character* OldMove)
{
    // UE skips the last saved move when choosing a resend in case it combines.
    // A press cannot combine. Send it again before a newer timestamp can
    // supersede it on the server, keeping its original timestamp for deduplication.
    const auto& Saved = GetPredictionData_Client_Character()->SavedMoves;
    for (int32 I = Saved.Num() - 1; I >= 0; --I)
    {
        const auto* Candidate = static_cast<const FRidingMove*>(Saved[I].Get());
        if (horse::resendJump(Candidate->bSavedFreshJumpRequest, Candidate == NewMove || Candidate == PendingMove,
                              Candidate->bOldTimeStampBeforeReset))
        {
            OldMove = Candidate;
            break;
        }
    }
    Super::CallServerMovePacked(NewMove, PendingMove, OldMove);
}

void URidingMovement::ReplicateMoveToServer(float Delta, const FVector& Input)
{
    // The engine advances the timestamp by the whole frame but clamps the simulated
    // move. Split a hitch before prediction so the server replays the same travel.
    const float Limit = GetPredictionData_Client_Character()->MaxMoveDeltaTime * CharacterOwner->GetActorTimeDilation();
    const int32 Count = horse::hitchSplits(Delta, Limit);
    for (int32 I = 0; I < Count && HasValidData(); ++I)
    {
        Super::ReplicateMoveToServer(Delta / Count, Input);

        static const bool bJumpBufferDiagnostics = FParse::Param(FCommandLine::Get(), TEXT("JumpBufferDiagnostics"));
        if (bJumpBufferDiagnostics && HasValidData())
        {
            const auto* Data = GetPredictionData_Client_Character();
            FString Moves;
            for (const FSavedMovePtr& Saved : Data->SavedMoves)
                if (Saved.IsValid())
                    Moves += FString::Printf(TEXT(" [%.6f jump=%d pending=%d]"), Saved->TimeStamp,
                        !!(Saved->GetCompressedFlags() & FSavedMove_Character::FLAG_JumpPressed),
                        Saved == Data->PendingMove);
            UE_LOG(LogTemp, Display, TEXT("JumpBuffer client moves horse %s timestamp %.6f ack %.6f ackValid %d saved %d%s"),
                *CharacterOwner->GetName(), Data->CurrentTimeStamp,
                Data->LastAckedMove.IsValid() ? Data->LastAckedMove->TimeStamp : 0.f,
                Data->LastAckedMove.IsValid(), Data->SavedMoves.Num(), *Moves);
        }
    }
}

void URidingMovement::StartNewPhysics(float Delta, int32 Iterations)
{
    // Subdivide the outer move once. Unreal can change modes and spend the
    // remainder of a step in a nested call (particularly on landing).
    if (Iterations || (!IsMovingOnGround() && !IsFalling()))
        return Super::StartNewPhysics(Delta, Iterations);

    bOrientRotationToMovement = !FaceController;
    bUseControllerDesiredRotation = FaceController;
    RotationRate.Yaw = FaceController ? horse::swing(float(Velocity.Size2D())) : horse::kTurnRateDeg;
    const FVector Input = Acceleration;
    const int32 Steps = horse::substeps(Delta);
    const float Dt = Delta / Steps;
    for (int32 I = 0; I < Steps && HasValidData(); ++I)
    {
        if (IsFalling())
            CoyoteTimeLeft = FMath::Max(0.f, CoyoteTimeLeft - Dt);
        if (Steering && !Input.IsNearlyZero())
            Acceleration = FRotator(0, UpdatedComponent->GetComponentRotation().Yaw + Steering * double(horse::kSteerDeg), 0).Vector() * Input.Size();
        // The first part of every takeoff is unchanged. A continued hold eases
        // gravity only on the way up, and only inside this fixed physics step.
        const float OriginalGravity = GravityScale;
        if (IsFalling() && bSustainEligible && bSustainJump && Velocity.Z > 0.f && Velocity.Z < 300.f)
            GravityScale *= .65f;
        Super::StartNewPhysics(Dt, Iterations);
        GravityScale = OriginalGravity;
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
