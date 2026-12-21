#pragma once

#include "Foundation/PastureProbe.h"
#include "GameFramework/Actor.h"
#include "CoyoteProbe.generated.h"

UCLASS()
class ACoyotePlatform : public AActor
{
    GENERATED_BODY()
public:
    ACoyotePlatform();
};

UCLASS()
class UCoyoteProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    virtual void BeginPlay() override;
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
    virtual void Drive(AHorseRunner& Self, float Dt) override;

private:
    UFUNCTION(Server, Reliable)
    void ServerRestart();
    UFUNCTION(Server, Reliable)
    void ServerCheckExpired();
    void ObservedSpinReplay(uint8 RequestId);
    UPROPERTY(Replicated)
    bool bServerRejected = false;
    int32 Stage = -1;
    float AirTime = 0.f, AfterJump = 0.f;
    bool bLocalJumped = false, bPeerJumped = false, bPeerSpin = false, bLocalSpin = false, bSpinReplayed = false;
};

UCLASS()
class UCoyoteProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UCoyoteProbeFeature() { ProbeClass = UCoyoteProbe::StaticClass(); }
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void HorseReady(AHorseRunner& Horse) override;
};
