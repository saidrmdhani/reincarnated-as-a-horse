#pragma once

#include "Foundation/PastureProbe.h"
#include "JumpBufferProbe.generated.h"

UCLASS()
class UJumpBufferProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    virtual void BeginPlay() override;
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;

private:
    UFUNCTION()
    void MovementChanged(ACharacter* Character, EMovementMode Previous, uint8 PreviousCustom);
    void InputEdge();
    void InputConsumed(bool bBuffered, bool bCoyote);
    void AuthorityMove(float TimeStamp, uint8 Flags);
    FString DiagnosticState(AHorseRunner& Self) const;

    UPROPERTY(Replicated)
    int32 ServerTakeoffs = 0;
    UPROPERTY(Replicated)
    int32 ServerLandings = 0;
    UPROPERTY(Replicated)
    int32 ServerDecodedMoves = 0;
    UPROPERTY(Replicated)
    int32 ServerJumpMoves = 0;
    UPROPERTY(Replicated)
    float ServerLastMoveTime = 0;
    UPROPERTY(Replicated)
    float ServerLastJumpTime = 0;
    int32 LocalTakeoffs = 0;
    int32 LocalLandings = 0, LocalEdges = 0, LocalConsumptions = 0, LocalReplayTransitions = 0;
    int32 Round = 0, Stage = 0;
    float StageTime = 0, GroundZ = 0;
    bool bReleased = false, bSuppressed = false, bDiagnostics = false, bLocalFlight = false, bServerFlight = false;
};

UCLASS()
class UJumpBufferProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UJumpBufferProbeFeature() { ProbeClass = UJumpBufferProbe::StaticClass(); }
};
