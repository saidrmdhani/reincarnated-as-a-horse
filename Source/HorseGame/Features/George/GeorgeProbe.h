#pragma once

#include "Foundation/PastureProbe.h"
#include "InputCoreTypes.h"
#include "GeorgeProbe.generated.h"

class AGeorge;
class AGeorgeProp;
class UPaddockMouth;

// What both probes share: the yard census, comparing a client's George with the server's, and
// moving the rider by the server, since the yard is far from the start.
UCLASS(Abstract)
class UGeorgeProbeBase : public UPastureProbe
{
    GENERATED_BODY()
public:
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
    // One George and five props, each told apart. bExcess is set when there are too many.
    bool SeesYard(FString& Why, bool& bExcess) const;
    // Sends what this client sees until the server confirms it with bit Check of Agreed.
    void Offer(uint8 Check);
    bool Agrees(uint8 Check) const { return (Agreed & (1u << Check)) != 0; }
    // Asks the server to check the rider's mouth against George's prop.
    void Sample(uint8 Check, uint8 Which) { ServerSample(Check, Which); }
    // Moves the rider through the server and turns the camera the same way.
    void Stand(AHorseRunner& Self, const FVector& At, double Yaw);
    static bool Standing(const AHorseRunner& Self, const FVector& At, double Yaw);

    UFUNCTION(Server, Reliable)
    void ServerCompare(uint8 Check, uint8 Chore, uint8 Act, double Since, uint8 Carrying, FVector Seen);
    UFUNCTION(Server, Reliable)
    void ServerSample(uint8 Check, uint8 Which);
    UFUNCTION(Server, Reliable)
    void ServerPlace(FVector At, float Yaw);

private:
    UPROPERTY(Replicated)
    uint16 Agreed = 0;
    float OfferedAt = -1;
};

// Two riders in George's yard, starting at the apples. Each owes two PASS lines: one from the
// rider it drives and one for what it saw the other do.
//   Both    Exactly one George and five props, the same chore, act, since and carried item as the
//           server, an apple that rides in his hands without a grip and ends up in the crate.
//   Biter   Bites an apple on the ground and holds it for seven seconds. He must never take it or
//           make it jump. Then bites at a prop in his hands and gets nothing.
//   Blocker Stands on his path. He waits and stays put. When the rider leaves he walks on.
// Run with: Tools/test-server.sh PaddockField PaddockToys PaddockMouth George GeorgeProbe
UCLASS()
class UGeorgeProbe : public UGeorgeProbeBase
{
    GENERATED_BODY()
protected:
    virtual void Drive(AHorseRunner& Self, float Delta) override;
    virtual void Watch(AHorseRunner& Peer, float Delta) override;

private:
    bool Observe(const AGeorge& George);
    bool Bites(AHorseRunner& Self, const AGeorge& George, UPaddockMouth& Mouth);
    bool Blocks(AHorseRunner& Self, const AGeorge& George);
    void Next();
    void Tap(AHorseRunner& Self, bool bRelease);
    // Stands where the nose reaches this point, from the side with the most room.
    void Reach(AHorseRunner& Self, const FVector& Point, double Behind, double FirstYaw);

    // Both riders
    int32 Role = 0; // 1 bites, 2 blocks
    int32 Seeing = 0;
    int32 Apple = -1; // the apple seen in his hands
    float CarriedAt = 0;
    bool bDone = false;

    // The rider's own steps
    int32 Step = 0;
    float StepAt = 0;
    int32 Tries = 0;
    int32 Which = -1;
    FVector Goal = FVector::ZeroVector, LastAt = FVector::ZeroVector, Home = FVector::ZeroVector;
    double GoalYaw = 0, HomeYaw = 0, PlacedAt = 0;
    float SettledAt = -1;
    bool bWaited = false, bHome = false;
    FKey Pressed;
    float PressedAt = 0;

    // What this client saw the other rider do
    int32 PeerRole = 0;
    float Watched = 0;
    FVector Last = FVector::ZeroVector, Rest = FVector::ZeroVector;
    bool bLast = false;
};

// One rider sits in the yard and says when George is about to fetch something. A second client then
// joins and must see him exactly as the server does. Tools/George/late-join.sh runs it.
UCLASS()
class UGeorgeLateProbe : public UGeorgeProbeBase
{
    GENERATED_BODY()
public:
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;

protected:
    virtual void Drive(AHorseRunner& Self, float Delta) override;

private:
    bool bJoiner = false, bStarted = false, bCarried = false;
    int32 Cued = -1, Carried = 255;
    float SeenAt = 0;
};

// The probe session starts the day at the apples unless -GeorgeChore says otherwise, so the manifest
// lists nothing but features.
UCLASS()
class UGeorgeProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UGeorgeProbeFeature() { ProbeClass = UGeorgeProbe::StaticClass(); }
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
};

UCLASS()
class UGeorgeLateProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UGeorgeLateProbeFeature() { ProbeClass = UGeorgeLateProbe::StaticClass(); }
};
