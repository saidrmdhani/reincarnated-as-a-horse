#pragma once

#include "Foundation/PastureProbe.h"
#include "HorseGazeProbe.generated.h"

// Every horse arrives holding a glance to its left, as a late joiner would find it. Each rider then
// holds the look button, moves the mouse to look 60 degrees right, rides through all four gaits and
// a jump on a straight course, and lets go. The other rider must see the held glance on arrival,
// the posed head turned right in every gait and in the air, an unchanged heading and the head home.
UCLASS()
class UHorseGazeProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;
    virtual void Watch(AHorseRunner& Peer, float DeltaTime) override;

private:
    float Clock = 0; // seconds since this rider started driving
    bool bStarted = false;
    float Heading = 0, Drift = 0;
    float MostAccepted = 0;
    float GoneHome = -1;

    // Watcher
    bool bFirstSight = true, bArrived = false;
    float ArrivedYaw = 0, LeftTurn = 0, RightTurn = 0;
    uint8 GaitsHeld = 0;
    bool bHeldInAir = false, bSawRight = false;
    float PeerHeading = 0, PeerDrift = 0;
    float HomeFor = 0, HomeTurn = 0;
};

UCLASS()
class UHorseGazeProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UHorseGazeProbeFeature() { ProbeClass = UHorseGazeProbe::StaticClass(); }
    virtual void OnWorldBeginPlay(UWorld& World) override;

    static constexpr float ArrivalYaw = -45;
};

// Each rider asks the server for an impossible look, a look that is not a direction and an extreme
// mouse sweep, then opens a menu while still holding the button. The server must clamp the first
// and third, refuse the second with a reason, and the menu must send the head home without turning
// the horse. The other rider must never see the head beyond the neck's arc.
UCLASS()
class UHorseGazeRefusalProbe : public UPastureProbe
{
    GENERATED_BODY()
protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;
    virtual void Watch(AHorseRunner& Peer, float DeltaTime) override;

private:
    float Clock = 0;
    int32 Step = 0;
    bool bStarted = false;
    float Heading = 0, Drift = 0;
    FString Clamped, Swept, Refused, Menu;

    // Watcher
    float MostTurn = 0, MostAccepted = 0;
    bool bOutOfArc = false;
    float PeerHeading = 0, PeerDrift = 0;
    bool bPeerSeen = false;
    float HomeFor = 0;
    bool bSawTurn = false;
};

UCLASS()
class UHorseGazeRefusalProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UHorseGazeRefusalProbeFeature() { ProbeClass = UHorseGazeRefusalProbe::StaticClass(); }
};

// Real input in the default mouse riding mode. Each rider presses the actual right mouse button and
// sends mouse movement, as a player does. The horse must not turn while the head looks right. After
// the release the head comes home and the same mouse movement turns the horse, so the check would
// notice if the mouse had simply stopped working. The other rider sees the look and no turn.
UCLASS()
class UHorseGazeMouseProbe : public UPastureProbe
{
    GENERATED_BODY()
protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;
    virtual void Watch(AHorseRunner& Peer, float DeltaTime) override;

private:
    float Clock = 0;
    bool bStarted = false;
    float StartYaw = 0, LookingDrift = 0, MostAccepted = 0;

    // Watcher
    bool bPeerSeen = false, bSawLook = false;
    float PeerYaw = 0, PeerLookingDrift = 0, PeerTurn = 0;
};

UCLASS()
class UHorseGazeMouseProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UHorseGazeMouseProbeFeature() { ProbeClass = UHorseGazeMouseProbe::StaticClass(); }
};
