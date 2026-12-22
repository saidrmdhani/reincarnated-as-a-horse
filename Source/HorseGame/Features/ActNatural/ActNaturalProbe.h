#pragma once

#include "Foundation/PastureProbe.h"
#include "ActNaturalProbe.generated.h"

class APaddockToy;

// Two riders act natural through the ordinary keys: with a full mouth, at speed, collapsed and in
// the air. They end grazing side by side, one of them conspicuously late.
UCLASS()
class UActNaturalProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    void Prepare(AHorseRunner& Horse); // server: one bale within reach

protected:
    virtual void Drive(AHorseRunner& Self, float Delta) override;
    virtual void Watch(AHorseRunner& Peer, float Delta) override;

private:
    void Next();
    void Stalled(const TCHAR* What);
    void Capture(AHorseRunner& Self);

    UFUNCTION(Server, Reliable)
    void ServerMuddy();
    // Told to every peer, so each knows which grazing is the last one.
    UFUNCTION(Server, Reliable)
    void ServerFinal();
    UPROPERTY(Replicated)
    bool bFinal = false;

    int32 Stage = 0, Shots = 0;
    float Since = 0, Together = 0;
    bool bAsked = false, bPressed = false, bReported = false;
    TWeakObjectPtr<APaddockToy> Dropped;
};

UCLASS()
class UActNaturalProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UActNaturalProbeFeature() { ProbeClass = UActNaturalProbe::StaticClass(); }
    virtual void HorseReady(AHorseRunner& Horse) override;
};
