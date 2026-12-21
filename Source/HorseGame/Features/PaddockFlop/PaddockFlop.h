#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/NetSerialization.h"
#include "Foundation/PastureFeature.h"
#include "PaddockFlop.generated.h"

class AHorseRunner;
class UNaqeebMesh;

UCLASS()
class UPaddockFlopFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void HorseReady(AHorseRunner& Horse) override;
};

UENUM()
enum class EPaddockPosture : uint8 { Standing, Limp, Tail, Towed, Braced };

// The capsule is the only moving body. Neither the spring arm nor a held prop inherits the roll.
UCLASS()
class UPaddockFlop : public UActorComponent
{
    GENERATED_BODY()
public:
    UPaddockFlop();
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    bool IsDown() const { return Posture != EPaddockPosture::Standing; }
    bool IsOffered() const { return Posture == EPaddockPosture::Tail; }
    bool IsLaunchReady() const { return Posture == EPaddockPosture::Braced; }
    AHorseRunner* Holder() const;

    void RequestFlop();
    void RequestOffer();
    void RequestLaunch();

    // Authority only. The mouth owns reach and line of sight. This side owns consent.
    bool TryTow(AHorseRunner* Rider);
    bool TryLaunch(AHorseRunner* Kicker, FVector Direction);
    bool TryNudge(AHorseRunner* Kicker, FVector Direction);
    void BreakContact();
    void Rescue();

private:
    UPROPERTY(ReplicatedUsing=OnRep_Posture)
    EPaddockPosture Posture = EPaddockPosture::Standing;
    UPROPERTY(Replicated)
    TObjectPtr<AHorseRunner> Puller;
    // Unreal normally predicts an autonomous character locally. The server drives it while limp.
    UPROPERTY(Replicated)
    FVector_NetQuantize10 DownAt = FVector::ZeroVector;
    UPROPERTY(Replicated)
    float DownYaw = 0;

    UFUNCTION()
    void OnRep_Posture();
    UFUNCTION(Server, Reliable)
    void ServerToggleFlop(uint32 Epoch, bool bClientSawDown);
    UFUNCTION(Server, Reliable)
    void ServerPose(EPaddockPosture Wanted, uint32 Epoch);
    UFUNCTION(Client, Reliable)
    void ClientRecovered(FVector_NetQuantize10 At, float Yaw);

    void Stand(AHorseRunner& Horse);
    void Slide(AHorseRunner& Horse, float Delta);
    void Animate(AHorseRunner& Horse, float Delta);

    FVector SlideVelocity = FVector::ZeroVector;
    double ProtectedUntil = 0, NextPose = 0;
    double NudgeProtectedUntil = 0;
    float Roll = 0, Tail = 0, Brace = 0, Loose = 0;
    TWeakObjectPtr<UNaqeebMesh> Visual;
};
