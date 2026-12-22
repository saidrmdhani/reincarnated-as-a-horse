#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Features/ActNatural/Natural.h"
#include "Foundation/PastureFeature.h"
#include "ActNatural.generated.h"

class AHorseRunner;
class APlayerController;
class UNaqeebMesh;
class USkeletalMesh;

UCLASS()
class UActNaturalFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void HorseReady(AHorseRunner& Horse) override;
};

// The act and its start travel as one value, so no peer pairs a new act with an old start.
USTRUCT()
struct FNaturalAct
{
    GENERATED_BODY()

    UPROPERTY()
    uint8 Act = 0;
    UPROPERTY()
    double Since = 0;
    // The owner's last request this answers, so the owner knows when to trust it.
    UPROPERTY()
    uint8 Answered = 0;

    bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess);
    bool operator==(const FNaturalAct& Other) const { return Act == Other.Act && Since == Other.Since && Answered == Other.Answered; }
};

template<>
struct TStructOpsTypeTraits<FNaturalAct> : public TStructOpsTypeTraitsBase2<FNaturalAct>
{
    enum { WithNetSerializer = true, WithIdenticalViaEquality = true };
};

// One press stops the horse, drops what it holds and puts its head in the grass. It changes
// nothing else: mud, witnesses and anything already done stay as they were.
UCLASS()
class UActNatural : public UActorComponent
{
    GENERATED_BODY()
public:
    UActNatural();
    virtual void BeginPlay() override;
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    // The owning rider's press: starts the act, or stops it.
    void Press();

    bool IsActing() const { return Act().act != actnatural::Act::Idle; }
    bool IsGrazing() const { return Act().act == actnatural::Act::Grazing; }
    // Server time the current act began.
    double Since() const { return State.Since; }
    // How far down this peer draws the head, 0 to 1.
    double Lowered() const { return Head.down; }
    // One line for the rider's own hint, empty most of the time.
    FString Feedback() const;

private:
    UPROPERTY(Replicated)
    FNaturalAct State;

    UFUNCTION(Server, Reliable)
    void ServerStart(uint32 Epoch, uint8 Request);
    UFUNCTION(Server, Reliable)
    void ServerStop(uint8 Request);
    UFUNCTION(Client, Reliable)
    void ClientRefused(uint8 Reason);

    actnatural::State Act() const { return {actnatural::Act(State.Act), State.Since}; }
    void Set(const actnatural::State& Next);
    actnatural::Body Look(AHorseRunner& Horse) const;
    void ReadInput(AHorseRunner& Horse, APlayerController& Rider);
    void Stop();
    void Animate(AHorseRunner& Horse, float Delta);

    uint32 StartEpoch = 0; // server: get-free, rescue and reset change it
    // Owning rider only.
    uint8 Asked = 0;        // number of the last request
    bool bWanted = false;   // what it should lead to, trusted until the server answers
    bool bHeldMove = false; // still pushing the stick from before the press
    double RefusedUntil = 0;
    uint8 Refused = 0;
    bool Acting() const { return Asked == State.Answered ? IsActing() : bWanted; }

    actnatural::Poser Poser;
    actnatural::Head Head;
    UPROPERTY()
    TObjectPtr<USkeletalMesh> Model;
    TWeakObjectPtr<UNaqeebMesh> Visual;
};
