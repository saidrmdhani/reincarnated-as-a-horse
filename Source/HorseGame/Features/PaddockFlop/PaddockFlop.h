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

// Recovery generation and posture must reach an owner as one replication value.
USTRUCT()
struct FPaddockPostureState
{
    GENERATED_BODY()

    UPROPERTY()
    EPaddockPosture Posture = EPaddockPosture::Standing;
    UPROPERTY()
    uint32 Recovery = 0;
    // Counts falls from standing, so a late stand response cannot move a newer flop.
    UPROPERTY()
    uint8 Flops = 0;

    bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess);
    bool operator==(const FPaddockPostureState& Other) const
    {
        return Posture == Other.Posture && Recovery == Other.Recovery && Flops == Other.Flops;
    }
};

template<>
struct TStructOpsTypeTraits<FPaddockPostureState> : public TStructOpsTypeTraitsBase2<FPaddockPostureState>
{
    enum { WithNetSerializer = true, WithIdenticalViaEquality = true };
};

// The capsule is the only moving body. Neither the spring arm nor a held prop inherits the roll.
UCLASS()
class UPaddockFlop : public UActorComponent
{
    GENERATED_BODY()
public:
    UPaddockFlop();
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    bool IsDown() const { return Pose.Posture != EPaddockPosture::Standing; }
    bool IsOffered() const { return Pose.Posture == EPaddockPosture::Tail; }
    bool IsLaunchReady() const { return Pose.Posture == EPaddockPosture::Braced; }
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
    friend class FPaddockFlopRecovery;
    friend class UPaddockFlopRapidProbe;
    friend class UPaddockFlopRecoveryOrderProbe;
    UPROPERTY(ReplicatedUsing=OnRep_Posture)
    FPaddockPostureState Pose;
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
    void ServerToggleFlop(uint32 Recovery, bool bClientSawDown);
    UFUNCTION(Server, Reliable)
    void ServerPose(EPaddockPosture Wanted, uint32 Recovery);
    UFUNCTION(Client, Reliable)
    void ClientRecovered(FVector_NetQuantize10 At, float Yaw, uint8 Flops);

    void Stand(AHorseRunner& Horse);
    void ResetBody(bool bInvalidatePending);
    void Slide(AHorseRunner& Horse, float Delta);
    void Animate(AHorseRunner& Horse, float Delta);

    FVector SlideVelocity = FVector::ZeroVector;
    double ProtectedUntil = 0, NextPose = 0;
    double NudgeProtectedUntil = 0;
    float Roll = 0, Tail = 0, Brace = 0, Loose = 0;
    TWeakObjectPtr<UNaqeebMesh> Visual;
};
