#pragma once

#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/CharacterMovementReplication.h"
#include "Foundation/HorseRules.h"
#include "RidingMovement.generated.h"

struct FRidingNetworkMove : FCharacterNetworkMoveData
{
    uint8 SpinRequest = 0;
    uint8 bSustainJump = 0;
    uint8 JumpNumber = 0; // sent only with a jump input
    virtual void ClientFillNetworkMoveData(const FSavedMove_Character& Move, ENetworkMoveType Type) override;
    virtual bool Serialize(UCharacterMovementComponent& Movement, FArchive& Ar, UPackageMap* Map, ENetworkMoveType Type) override;
};

struct FRidingMoveDataContainer : FCharacterNetworkMoveDataContainer
{
    FRidingMoveDataContainer();
    FRidingNetworkMove Moves[3];
};

struct FRidingSpinPrediction
{
    float PressTime = -1, TakeoffTime = 0, TakeoffZ = 0;
    bool bBoosted = false, bJumpTakeoff = false, bValid = false;
};

// Relative steering and gait are inputs to each predicted move, including server replay.
UCLASS()
class URidingMovement : public UCharacterMovementComponent
{
    GENERATED_BODY()
public:
    URidingMovement();
    virtual bool ShouldUsePackedMovementRPCs() const override { return true; }
    virtual void CallServerMovePacked(const FSavedMove_Character* NewMove, const FSavedMove_Character* PendingMove,
                                      const FSavedMove_Character* OldMove) override;
    bool IsApplyingAdjustment() const { return bApplyingClientAdjustment; }
    virtual float GetMaxAcceleration() const override;
    virtual float GetMaxSpeed() const override;
    virtual void CalcVelocity(float Dt, float Friction, bool bFluid, float BrakingDeceleration) override;
    virtual void ApplyVelocityBraking(float Dt, float Friction, float BrakingDeceleration) override;
    virtual void OnMovementModeChanged(EMovementMode PreviousMovementMode, uint8 PreviousCustomMode) override;
    virtual bool DoJump(bool bReplayingMoves, float DeltaTime) override;
    virtual void ControlledCharacterMove(const FVector& InputVector, float DeltaSeconds) override;
    virtual bool ClientUpdatePositionAfterServerUpdate() override;
    // A correction first puts the rider where the server last saw them. Replays the moves made
    // since, so input is sampled against the present and not that older place.
    void ReplayPendingCorrection();
    virtual void ClientAdjustPosition_Implementation(float TimeStamp, FVector NewLoc, FVector NewVel,
        FMovementBaseInterfaceData* NewBase, FName NewBaseBoneName, bool bHasBase,
        bool bBaseRelativePosition, uint8 ServerMovementMode,
        TOptional<FRotator> OptionalRotation = TOptional<FRotator>()) override;
    bool CanUseCoyoteJump() const { return IsFalling() && CoyoteTimeLeft > 0.f; }
    float CoyoteTimeLeft = 0.f;
    static constexpr float CoyoteWindow = .12f;
    float CoyoteBeforeJump = 0.f;
    bool bCoyoteSnapshotPending = false;
    DECLARE_MULTICAST_DELEGATE_OneParam(FSpinMove, uint8);
    FSpinMove ServerSpinMove;
    FSpinMove ReplaySpinMove;
    // Diagnostics may observe decoded authority moves without changing them.
    DECLARE_MULTICAST_DELEGATE_TwoParams(FServerMoveObserved, float, uint8);
    FServerMoveObserved ServerMoveObserved;
    FSimpleMulticastDelegate CorrectionReplayObserved; // the unacknowledged moves are still saved
    FSimpleMulticastDelegate BeforeControlledMove;
    DECLARE_DELEGATE_OneParam(FGetSpinPrediction, FRidingSpinPrediction&);
    DECLARE_DELEGATE_OneParam(FSetSpinPrediction, const FRidingSpinPrediction&);
    FGetSpinPrediction CaptureSpinPrediction;
    FSetSpinPrediction RestoreSpinPrediction;
    uint8 QueueSpinMove();
    uint8 PendingSpinRequest = 0;
    float SpinRepeatTime = 0;
    bool bSpinEdgePending = false;
    bool FaceController = false;
    // Physical hold for the accepted jump, separate from forgiven jump retries.
    bool bSustainJump = false;
    bool bSustainEligible = false;
    // Local input-origin bookkeeping only; never sent to or trusted by authority.
    horse::JumpRequest JumpRequest;
    // Which press each jump input belongs to. The number travels with the move.
    horse::JumpNumber JumpNumber;
    bool bReplayMoveHasFreshJumpRequest = false;
    int8 Steering = 0;
    virtual FNetworkPredictionData_Client* GetPredictionData_Client() const override;
    virtual void UpdateFromCompressedFlags(uint8 Flags) override;
    virtual void ReplicateMoveToServer(float Delta, const FVector& Input) override;
    virtual void StartNewPhysics(float Delta, int32 Iterations) override;
    virtual void PhysicsRotation(float Delta) override;
    virtual bool MoveUpdatedComponentImpl(const FVector& Delta, const FQuat& Rotation, bool Sweep,
                                          FHitResult* Hit, ETeleportType Teleport) override;

private:
    // The sine of the ground's rise along this direction. Positive climbs.
    float Rise(const FVector& Along) const;
    bool bReinedBack = false; // only inside CalcVelocity
    FRidingMoveDataContainer MoveData;
    bool bApplyingClientAdjustment = false;
};
