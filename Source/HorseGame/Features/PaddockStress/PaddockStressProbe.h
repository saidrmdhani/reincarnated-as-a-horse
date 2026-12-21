#pragma once

#include "CoreMinimal.h"
#include "Foundation/PastureProbe.h"
#include "PaddockStressProbe.generated.h"

// A test-only start grid. After staging, only ordinary player requests drive the session.
UCLASS()
class UPaddockStressProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
protected:
    void Drive(AHorseRunner& Self, float Delta) override;
private:
    UFUNCTION(Server, Reliable)
    void Ready();
    UPROPERTY(Replicated)
    double Start = 0;
    UPROPERTY(Replicated)
    int32 Lane = INDEX_NONE;
    bool bAnnounced = false, bReady = false, bSent = false, bDone = false;
    bool bGrip = false, bDropped = false, bVeto = false, bLaunched = false, bSawVote = false;
    bool bUpright = false, bRecovered = false;
    bool bKickPulse = false, bPulseBaseline = false;
    uint32 BeforeKick = 0;
    double Previous = -1;
    FVector ReturnAt = FVector::ZeroVector;
};

UCLASS()
class UPaddockStressProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UPaddockStressProbeFeature() { ProbeClass = UPaddockStressProbe::StaticClass(); }
};
