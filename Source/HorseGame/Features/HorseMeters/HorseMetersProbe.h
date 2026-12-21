#pragma once

#include "Foundation/PastureProbe.h"
#include "HorseMetersProbe.generated.h"

class UHorseMeters;

// Two riders get different test data on the server and check only their own meters change.
// Each rider first sees its starting levels, then asks the server for its test data: the first
// horse to join loses Health and the second loses Happiness. The rider then gallops and jumps and
// both values must hold. Each client also fails if the other player's meters ever reach it.
// Run with: Tools/test-server.sh HorseMetersProbe (or --listen HorseMetersProbe, where the host rides)
UCLASS()
class UHorseMetersProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    // Server: the order this horse joined in, from 0.
    int32 Slot = INDEX_NONE;

protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;
    virtual void Watch(AHorseRunner& Peer, float DeltaTime) override;

    // Late join: the first horse gets its test data at once and the second keeps its start.
    bool bLateJoin = false;

private:
    UFUNCTION(Server, Reliable)
    void ServerApplyTestData();

    void ApplyTestData();
    bool Holds(const UHorseMeters& Meters) const;
    FString Describe(const UHorseMeters& Meters) const;

    // What the server set, sent to every peer. Only the owner can compare it with real meters.
    UPROPERTY(Replicated)
    int32 ExpectHealth = -1;

    UPROPERTY(Replicated)
    int32 ExpectHappiness = -1;

    bool bApplied = false; // server
    bool bLeftGround = false;
    int32 Step = 0;
    float StepAt = 0;
};

UCLASS()
class UHorseMetersProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UHorseMetersProbeFeature() { ProbeClass = UHorseMetersProbe::StaticClass(); }
    virtual void HorseReady(AHorseRunner& Horse) override;

private:
    int32 NextSlot = 0;
};

// The first rider's Health drops before anyone else arrives. A second rider joins later and must
// see its own starting levels, while the first keeps its changed Health.
// Run with: Tools/HorseMeters/late-join.sh
UCLASS()
class UHorseMetersLateJoinProbe : public UHorseMetersProbe
{
    GENERATED_BODY()
public:
    UHorseMetersLateJoinProbe() { bLateJoin = true; }
};

UCLASS()
class UHorseMetersLateJoinProbeFeature : public UHorseMetersProbeFeature
{
    GENERATED_BODY()
public:
    UHorseMetersLateJoinProbeFeature() { ProbeClass = UHorseMetersLateJoinProbe::StaticClass(); }
};

// Watches without driving while the date grove probe gallops, eats and dances. The starting
// levels must hold throughout, and the horse must gallop and eat for the check to count.
// Run with: Tools/test-server.sh DateGrove DateGroveProbe HorseMetersSteadyProbe
UCLASS()
class UHorseMetersSteadyProbe : public UPastureProbe
{
    GENERATED_BODY()
protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;
    virtual void Watch(AHorseRunner& Peer, float DeltaTime) override;

private:
    float AteAt = -1;
    bool bGalloped = false;
    bool bJumped = false;
};

UCLASS()
class UHorseMetersSteadyProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UHorseMetersSteadyProbeFeature() { ProbeClass = UHorseMetersSteadyProbe::StaticClass(); }
};
