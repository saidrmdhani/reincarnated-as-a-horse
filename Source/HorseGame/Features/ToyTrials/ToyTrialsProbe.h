#pragma once
#include "Foundation/PastureProbe.h"
#include "ToyTrialsProbe.generated.h"

class ATrialShelfObject;

// Opt in with ToyTrialsProbe and -ToyTrial=Bucket or -ToyTrial=Apple.
UCLASS()
class UToyTrialsProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    void SetFixture(ATrialShelfObject* Object) { Fixture = Object; }
    void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
protected:
    void Drive(AHorseRunner& Self, float Delta) override;
private:
    UPROPERTY(Replicated) TObjectPtr<ATrialShelfObject> Fixture;
    UFUNCTION(Server, Reliable) void ServerRestore();
    int32 Stage = 0;
    float Started = 0;
    bool bKeyReleased = false, bSawPeer = false;
};

UCLASS()
class UToyTrialsProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UToyTrialsProbeFeature() { ProbeClass = UToyTrialsProbe::StaticClass(); }
    void HorseReady(AHorseRunner& Horse) override;
};
