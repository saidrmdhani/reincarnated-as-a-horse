#pragma once

#include "GameFramework/CharacterMovementComponent.h"
#include "RidingMovement.generated.h"

// Relative steering and gait are inputs to each predicted move, including server replay.
UCLASS()
class URidingMovement : public UCharacterMovementComponent
{
    GENERATED_BODY()
public:
    URidingMovement();
    virtual float GetMaxAcceleration() const override;
    virtual void OnMovementModeChanged(EMovementMode PreviousMovementMode, uint8 PreviousCustomMode) override;
    virtual bool DoJump(bool bReplayingMoves, float DeltaTime) override;
    bool CanUseCoyoteJump() const { return IsFalling() && CoyoteTimeLeft > 0.f; }
    float CoyoteTimeLeft = 0.f;
    static constexpr float CoyoteWindow = .12f;
    bool FaceController = false;
    int8 Steering = 0;
    virtual FNetworkPredictionData_Client* GetPredictionData_Client() const override;
    virtual void UpdateFromCompressedFlags(uint8 Flags) override;
    virtual void ReplicateMoveToServer(float Delta, const FVector& Input) override;
    virtual void StartNewPhysics(float Delta, int32 Iterations) override;
    virtual void PhysicsRotation(float Delta) override;
    virtual bool MoveUpdatedComponentImpl(const FVector& Delta, const FQuat& Rotation, bool Sweep,
                                          FHitResult* Hit, ETeleportType Teleport) override;
};
