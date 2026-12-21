#pragma once

#include "Foundation/PastureProbe.h"
#include "GameFramework/Actor.h"
#include "JumpReliabilityProbe.generated.h"

class UBoxComponent;
class USceneComponent;

// Test-only obstacle, created over one rider after the ordinary-jump rounds.
UCLASS()
class AJumpReliabilityCeiling : public AActor
{
    GENERATED_BODY()
public:
    AJumpReliabilityCeiling();
    virtual void BeginPlay() override;
private:
    UPROPERTY()
    TObjectPtr<USceneComponent> Root;
    UPROPERTY()
    TObjectPtr<UBoxComponent> Box;
};

UCLASS()
class UJumpReliabilityProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    virtual void BeginPlay() override;
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
    virtual void Drive(AHorseRunner& Self, float Delta) override;

private:
    UFUNCTION()
    void MovementChanged(ACharacter* Character, EMovementMode Previous, uint8 PreviousCustom);
    void InputEdge();
    void InputConsumed(bool bBuffered, bool bCoyote);
    void AuthorityMove(float TimeStamp, uint8 Flags);
    void CorrectionReplay();
    UFUNCTION(Server, Reliable)
    void ServerArmCeiling();
    UFUNCTION(Server, Reliable)
    void ServerArmGroundedRetry();
    UFUNCTION(Server, Reliable)
    void ServerVerifyGroundedRetry();

    UPROPERTY(Replicated) TObjectPtr<AJumpReliabilityCeiling> Ceiling;
    UPROPERTY(Replicated) int32 ServerTakeoffs = 0;
    UPROPERTY(Replicated) int32 ServerLandings = 0;
    UPROPERTY(Replicated) float ServerAirTime = 0;
    UPROPERTY(Replicated) bool bServerCeilingVerified = false;
    UPROPERTY(Replicated) bool bGroundedRetryArmed = false;
    UPROPERTY(Replicated) bool bGroundedRetryObserved = false;
    UPROPERTY(Replicated) bool bGroundedRetryChecked = false;
    UPROPERTY(Replicated) bool bGroundedRetryNoExtra = false;
    int32 RetryBaseTakeoffs = 0, RetryBaseLandings = 0;
    double RetryObservedMoveTime = 0;
    int32 LocalEdges = 0, LocalTakeoffs = 0, LocalLandings = 0, ReplayTransitions = 0;
    int32 LocalConsumptions = 0, BaseConsumptions = 0;
    int32 CorrectionsObserved = 0, CorrectionsWithJumpMove = 0;
    int32 BaseEdges = 0, BaseLocalTakeoffs = 0, BaseLocalLandings = 0;
    int32 BaseServerTakeoffs = 0, BaseServerLandings = 0;
    int32 Round = 0, Stage = 0;
    float StageTime = 0, LocalTakeoffTime = 0, LocalAirTime = 0, LastCeilingRequest = -10;
    float LastRetryRequest = -10;
    double ServerTakeoffTime = 0;
    bool bLocalFlight = false, bServerFlight = false, bReleased = false;
    bool bOwnerJumpRequest = false, bBufferedEdge = false, bBufferedRequest = false, bBufferedJumpInactive = false;
    bool bBufferedConsumedCoyote = false;
    bool bStarterReleased = false, bBufferedDone = false;
    float BufferedGroundZ = 0;
    bool HasClearanceFixture(AHorseRunner& Horse) const;
    float FixtureClearance(AHorseRunner& Horse) const;
    FString State(AHorseRunner& Horse) const;
};

UCLASS()
class UJumpReliabilityProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UJumpReliabilityProbeFeature() { ProbeClass = UJumpReliabilityProbe::StaticClass(); }
    virtual void OnWorldBeginPlay(UWorld& World) override;
};
