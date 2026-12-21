#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Foundation/PastureFeature.h"
#include "PaddockMouth.generated.h"

class STextBlock;
class SWidget;
class APlayerController;

namespace Paddock
{
bool InputActive(AHorseRunner& Horse);
bool InterruptPressed(const APlayerController& Player);
void Release(AHorseRunner& Horse);
bool Down(AHorseRunner& Horse);
uint32 Epoch(AHorseRunner& Horse);
}

UCLASS()
class UPaddockMouth : public UActorComponent
{
    GENERATED_BODY()
public:
    UPaddockMouth();
    void TickComponent(float Dt, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    void EndPlay(const EEndPlayReason::Type Reason) override;
    void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    void LetGo();
    void Bite();
    void Vote(bool bYes);
    void Rescue(bool bSelf);
    void ReleaseNow();
    void PrepareRescue(); // Authority only: invalidate queued actions and release all experiments.
    AActor* Held() const { return Target.Get(); }
    uint32 Generation() const { return Round; }
    bool Voting() const { return Ballot != 0; }

private:
    friend class UPaddockMouthFeature;
    friend class FPaddockGripSelectionTest;
    UPROPERTY(Replicated)
    TObjectPtr<AActor> Target;
    UPROPERTY(Replicated)
    uint32 Round = 1;
    UPROPERTY(Replicated)
    uint32 Ballot = 0;
    int32 Slot = INDEX_NONE;
    double NextBite = 0, NextRescue = 0;
    bool bActive = false, bGuide = false;
    FString Message, LastText;
    double Until = 0;
    TSharedPtr<SWidget> Overlay;
    TSharedPtr<STextBlock> Label;

    void UpdateHud();
    void FindGrip(AHorseRunner& Horse);
    void Drive(AHorseRunner& Horse);
    UFUNCTION(Server, Reliable)
    void ServerRelease();
    UFUNCTION(Server, Reliable)
    void ServerBite(uint32 AtRound);
    UFUNCTION(Server, Reliable)
    void ServerRescue(uint32 AtRound, bool bSelf);
    UFUNCTION(Server, Reliable)
    void ServerVote(uint32 AtRound, uint32 Poll, bool bYes);
    UFUNCTION(Client, Reliable)
    void Notice(const FString& Text, float Duration = 2.f);
};

UCLASS()
class UPaddockMouthFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    void HorseReady(AHorseRunner& Horse) override;
    void Deinitialize() override;
    void CastVote(UPaddockMouth& Voter, uint32 Poll, bool bYes);
    void Cancel(const FString& Reason);
private:
    uint32 Serial = 0;
    double NextVote = 0;
    FTimerHandle Expiry;
    TSet<TWeakObjectPtr<UPaddockMouth>> Pending;
    TArray<TWeakObjectPtr<UPaddockMouth>> Roster;
    void Expire();
    void Restore();
};
