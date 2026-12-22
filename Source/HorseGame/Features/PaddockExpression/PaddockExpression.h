#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Features/Passerby/Kick.h"
#include "Foundation/PastureFeature.h"
#include "PaddockExpression.generated.h"

class UAudioComponent;
class UNaqeebMesh;
class UProceduralMeshComponent;
class USkeletalMesh;
class UTextRenderComponent;

UCLASS()
class UPaddockExpressionFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void HorseReady(AHorseRunner& Horse) override;
};

UCLASS()
class UPaddockExpressionComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UPaddockExpressionComponent();
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    // Local rider inputs, also used by the multiplayer ride.
    void SetGaze(int8 Side);
    void BeginCall();
    void CancelCall();
    void FinishCall();
    void Kick();
    bool Calling() const;
    bool Striking() const; // From the wind-up until the hooves land.
    void ResetActions(); // Authority only, on personal or field rescue.
    int8 GazeSide() const { return Gaze; }
    uint32 CallsHeard() const { return Releases; }
    uint32 ContactsHeard() const { return Contacts; }
    uint32 HitsHeard() const { return Hits; }
    float LastStrength() const { return VoiceStrength; }

private:
    UFUNCTION(Server, Reliable)
    void ServerGaze(int8 Side, uint32 Epoch);
    UFUNCTION(Server, Reliable)
    void ServerBreath(bool Start, bool Commit, uint32 Epoch);
    UFUNCTION(Server, Reliable)
    void ServerKick(uint32 Epoch);
    UFUNCTION(NetMulticast, Reliable)
    void CallReleased(float Strength);
    UFUNCTION(NetMulticast, Reliable)
    void Contact(bool Hit);
    UFUNCTION(Client, Unreliable)
    void KickRefused();

    UPROPERTY(Replicated)
    int8 Gaze = 0;
    UPROPERTY(Replicated)
    double Inhale = -1;
    UPROPERTY(Replicated)
    double StrikeStart = -10;

    UPROPERTY()
    TObjectPtr<UNaqeebMesh> HorseMesh;
    UPROPERTY()
    TObjectPtr<USkeletalMesh> Model;
    UPROPERTY()
    TObjectPtr<UTextRenderComponent> Caption;
    UPROPERTY()
    TObjectPtr<UAudioComponent> Voice;
    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Jaw;
    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Breath;
    FQuat HeadBasis = FQuat::Identity;
    passerby::Kicker Rig;
    int8 KeySide = 0;
    bool KeyHeld = false, PendingStrike = false;
    double LastCall = -10, LocalRelease = -10, LastContact = -10, LastRefusal = -10;
    float VoiceStrength = 0, Look = 0, Ear = 0;
    bool Connected = false;
    uint32 Releases = 0;
    uint32 Contacts = 0, Hits = 0;
    void ReadInput(AHorseRunner& Horse);
    bool Strike(AHorseRunner& Horse);
    void Animate(float Delta, double Now);
    void PlayCall(float Strength);
};
