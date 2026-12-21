#pragma once

#include "CoreMinimal.h"
#include "Foundation/PastureFeature.h"
#include "Components/ActorComponent.h"
#include "Features/PaddockToys/PaddockToys.h"
#include "ToyTrials.generated.h"

class USphereComponent;
class UAudioComponent;
class UProceduralMeshComponent;

UCLASS()
class UTrialInteractionComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UTrialInteractionComponent();
    void Use();
    void GetFree();
    void ReleaseNow();
    FString Feedback() const;
    void EndPlay(const EEndPlayReason::Type Reason) override;
private:
    UFUNCTION(Server, Reliable) void ServerUse(uint32 Epoch);
    UFUNCTION(Server, Reliable) void ServerFree();
    UFUNCTION(Client, Reliable) void ClientFeedback(const FString& Message);
    FString LastFeedback;
    double FeedbackUntil = 0;
};

// Number is initial-only replicated by APaddockToy and identifies one shelf trial.
UCLASS(NotPlaceable)
class ATrialShelfObject : public APaddockToy
{
    GENERATED_BODY()
public:
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
    virtual void Kick(FVector Impulse, FVector Contact) override;
    virtual bool Rescue() override;
    virtual void ResetToy() override;
    virtual int32 GripCount() const override { return Number == 6 || Number == 7 || Wearer || bWornActive || bEaten || bRecovering ? 0 : 1; }
    virtual bool CountsAsBalanceBale() const override { return false; }
    bool UseBy(AHorseRunner& Horse);
    void RemoveFrom(AHorseRunner& Horse);
    AHorseRunner* WornBy() const { return Wearer; }
    bool IsEaten() const { return bEaten; }
private:
    FVector HomePosition = FVector::ZeroVector;
    FQuat HomeRotation = FQuat::Identity;
    FVector Extent = FVector(50);
    double NextBounce = 0;
    double NextBell = 0;
    FVector RecoveryAnchor = FVector::ZeroVector;
    FVector PreviousVelocity = FVector::ZeroVector;
    double NextRecovery = 0;
    double BranchAngle = 0;
    bool bWasHeld = false;
    bool bWornActive = false;
    UPROPERTY(ReplicatedUsing=OnRep_State) TObjectPtr<AHorseRunner> Wearer;
    UPROPERTY(ReplicatedUsing=OnRep_State) bool bEaten = false;
    UPROPERTY(ReplicatedUsing=OnRep_State) bool bRecovering = false;
    UPROPERTY(ReplicatedUsing=OnRep_Bend) int8 Bend = 0;
    UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> BranchTip;
    UPROPERTY(Transient) TObjectPtr<UAudioComponent> BellVoice;
    UFUNCTION(NetMulticast, Unreliable) void RingBell();
    UFUNCTION() void OnRep_State();
    UFUNCTION() void OnRep_Bend();
    bool FindSafePlacement(FVector& Out) const;
    void BeginRecovery(FVector Near);
};

// One candidate at a time. It uses the same server-owned bite, kick and reset
// paths as the existing bales, while its welded sphere supplies rolling contact.
UCLASS(NotPlaceable)
class ATrialBall : public APaddockToy
{
    GENERATED_BODY()
public:
    ATrialBall();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual bool Rescue() override;
    virtual void ResetToy() override;
    virtual bool CountsAsBalanceBale() const override { return false; }

private:
    UPROPERTY()
    TObjectPtr<USphereComponent> RoundContact;
    FVector HomePosition = FVector::ZeroVector;
};

UCLASS()
class UToyTrialsFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void HorseReady(AHorseRunner& Horse) override;
};
