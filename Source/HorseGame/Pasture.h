#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameStateBase.h"
#include "Foundation/HorseRules.h"
#include "Foundation/RidingInput.h"
#include "Pasture.generated.h"

class USpringArmComponent;
class UStaticMeshComponent;

UCLASS()
class APastureState : public AGameStateBase
{
    GENERATED_BODY()
public:
    APastureState();
    virtual void BeginPlay() override;

    // The built-in arena belongs to the default Entry map. Other levels bring their own ground.
    static bool UsesBuiltInArena(const FString& MapName);
};

UCLASS()
class APastureMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    APastureMode();
    virtual void InitGame(const FString& MapName, const FString& Options, FString& Error) override;
};

UENUM(BlueprintType)
enum class EHorseGait : uint8 { Walk, Trot, Canter, Gallop };

static_assert(uint8(EHorseGait::Gallop) + 1 == horse::kGaitCount && uint8(EHorseGait::Walk) == uint8(horse::Gait::Walk) &&
              uint8(EHorseGait::Trot) == uint8(horse::Gait::Trot) && uint8(EHorseGait::Canter) == uint8(horse::Gait::Canter) &&
              uint8(EHorseGait::Gallop) == uint8(horse::Gait::Gallop), "EHorseGait mirrors horse::Gait");

// The rule lives in Foundation/HorseRules.h and is tested natively (Tools/check Foundation).
using FRidingJumpBuffer = horse::JumpBuffer;

UCLASS()
class HORSEGAME_API AHorseRunner : public ACharacter
{
    GENERATED_BODY()
public:
    AHorseRunner(const FObjectInitializer& Initializer);
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    // Repeated Jump calls are one hold until StopJumping. Use JumpOnce for discrete taps.
    void JumpOnce();
    virtual void Jump() override;
    virtual void StopJumping() override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    virtual bool CanJumpWhileFalling() const override;

    DECLARE_MULTICAST_DELEGATE(FCoyoteJumped);
    FCoyoteJumped CoyoteJumped;
    // The local jump edge is sampled once for both ordinary and spin jumps.
    FSimpleMulticastDelegate JumpInputPressed;
    // A locally accepted input requests a jump; this does not imply takeoff.
    DECLARE_MULTICAST_DELEGATE_TwoParams(FJumpInputConsumed, bool, bool);
    FJumpInputConsumed JumpInputConsumed; // buffered, coyote

    UPROPERTY(ReplicatedUsing=ApplyGait, BlueprintReadOnly)
    EHorseGait Gait = EHorseGait::Walk;

    // Asks the server for a gait, as the 1-4 keys do. Call on the owning client.
    void RequestGait(EHorseGait Requested);

    // Maximum ground speed of a gait in Unreal units per second.
    static float GaitSpeed(EHorseGait Gait);

    // Input edges are local. Movement replay and replication update state only.
    DECLARE_MULTICAST_DELEGATE_OneParam(FGaitSelected, EHorseGait);
    FGaitSelected GaitSelected;

    FRidingInput RidingInput;

    // Turns this frame's jump button into at most one jump. Tick calls it once, before movement.
    void SampleJump(bool bJumpPressed, bool bJumpHeld, float DeltaSeconds, bool Active);

    // Visual integration points for Ride Naqeeb. Gameplay never reads these.
    USpringArmComponent* GetBoom() const { return Boom; }
    UStaticMeshComponent* GetPlaceholder() const { return Placeholder; }

private:
    FRidingJumpBuffer JumpBuffer;
    bool bReleaseBufferedJump = false;
    float ForgivenJumpRepeat = 0.f;

    UFUNCTION()
    void ApplyGait();

    UPROPERTY()
    TObjectPtr<USpringArmComponent> Boom;

    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> Placeholder;
};
