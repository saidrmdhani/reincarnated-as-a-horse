#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/EngineTypes.h"
#include "Foundation/PastureFeature.h"
#include "SpinJump.generated.h"

class ACharacter;
class AHorseRunner;
class UNaqeebMesh;
struct FRidingSpinPrediction;

UCLASS()
class USpinJumpFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    USpinJumpFeature();
    virtual void HorseReady(AHorseRunner& Horse) override;
};

// Double-tap Space or the controller's bottom button: the first tap jumps as usual, and a second tap soon after takeoff lifts the
// jump to about 2 m while the horse's head spins once. The rider predicts the boost, the server
// checks it, and every peer sees the spin.
UCLASS()
class USpinJump : public UActorComponent
{
    GENERATED_BODY()
public:
    USpinJump();
    virtual void BeginPlay() override;
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;

    // Seconds after the jump's own tap in which a second tap still counts.
    static constexpr float DoubleTapSeconds = .3f;
    // One repeated movement input can arrive after the original move was lost.
    static constexpr float ServerSlackSeconds = .12f;
    // Height of the boosted apex above the takeoff floor, in cm. An ordinary jump peaks near 90.
    static constexpr float ApexHeight = 200;
    // A standing horse only hops.
    static constexpr float MinSpeed = 50;
    // One full turn of the head. It finishes quickly if the horse lands first.
    static constexpr float SpinSeconds = .8f;

    // Why a boost is refused, or null when it is allowed. Age counts seconds since takeoff.
    static const TCHAR* Refusal(bool bFalling, bool bAlreadyBoosted, float Age, float Window, float ZVelocity, float Speed);
    // Vertical speed that carries the horse from Rise above its takeoff floor to ApexHeight.
    static float BoostSpeed(float Rise, float Gravity);
    // Head angle in degrees at a spin's progress from 0 to 1.
    static float SpinAngle(float Fraction);

    // A press of Space on the owning client, as the key does. The foundation still starts the
    // jump itself; this only decides whether the press is the second tap.
    void PressSpace();

    // Degrees the head is turned right now.
    float HeadAngle() const { return Progress < 1 ? SpinAngle(Progress) : 0; }

    UFUNCTION(Server, Reliable)
    void ServerHighJump();

    // Set on the rider for its last refused second tap.
    FString LastRefusal;
    bool bServerRefused = false;

private:
    UFUNCTION(Client, Reliable)
    void ClientRefused(const FString& Reason, uint8 RequestId);

    UFUNCTION()
    void OnRep_Spins();

    // Runs inside each move on the rider and the server, so both see the same takeoff.
    UFUNCTION()
    void MovementChanged(ACharacter* Character, EMovementMode PrevMovementMode, uint8 PreviousCustomMode);
    void CoyoteTakeoff();
    void ServerMoveBoost(uint8 RequestId);
    void ReplayMoveBoost(uint8 RequestId);
    void QueueTap();
    void ProcessPendingTap();
    void SavePrediction(FRidingSpinPrediction& State) const;
    void RestorePrediction(const FRidingSpinPrediction& State);
    double TakeoffClock() const;

    void Boost(AHorseRunner& Horse);

    // Counts boosts the server accepted. Peers start a spin when it changes.
    UPROPERTY(ReplicatedUsing=OnRep_Spins)
    uint8 Spins = 0;

    UPROPERTY()
    TObjectPtr<UNaqeebMesh> Naqeeb;

    float PressTime = -1; // when a tap on the ground last started a jump, rider only
    float TakeoffTime = 0;
    double TakeoffMoveTime = 0;
    float TakeoffZ = 0;
    float Progress = 1; // spin progress; 1 means not spinning
    bool bBoosted = false;
    bool bJumpTakeoff = false;
    bool bTapPending = false;
    uint8 LastServerRequest = 0, LocalRequest = 0, RevokedRequest = 0;
};
