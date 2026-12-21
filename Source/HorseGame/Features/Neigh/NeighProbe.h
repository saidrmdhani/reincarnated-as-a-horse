#pragma once

#include "Foundation/PastureProbe.h"
#include "NeighProbe.generated.h"

class UNeighCall;

// One call as a witness saw it, with the sound off.
struct FNeighSighting
{
    uint16 Serial = 0;
    uint8 Kind = 0;
    float Strength = 0, Pitch = 1;
    float Drawn = 0; // most breath seen drawn before the release
    int32 Puffs = 0; // most puffs in the air afterwards
    float Ring = 0; // widest ring, cm
    float Head = 0; // largest turn of the caller's posed Head bone from rest, degrees
    float EarOff = 180; // closest the witness's own posed ear came to facing the caller, degrees
    bool bCut = false;
};

// Two riders talk. The lead taps, then holds a full breath; the follower taps to cut it short. The
// lead holds again and the follower joins in harmony. The follower then draws a breath and loses
// input, which must never call. The lead spams taps until it is refused locally and by the server
// for still calling and for being out of breath. Each witness checks, without sound, every call it
// saw: when it was released, tap against held, cut and harmony, the breath, ring and head toss, and
// that its own horse's ears turned to the caller.
//
//   ./Tools/test-server.sh NeighProbe
//   ./Tools/Neigh/test-session.sh          (adds a late joiner, which must never voice an earlier call)
UCLASS()
class UNeighProbe : public UPastureProbe
{
    GENERATED_BODY()
protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;
    virtual void Watch(AHorseRunner& Peer, float DeltaTime) override;

private:
    void Lead(AHorseRunner& Self, UNeighCall& Neigh, UNeighCall& Other);
    void Follow(AHorseRunner& Self, UNeighCall& Neigh, UNeighCall& Other);
    void Encore(UNeighCall& Neigh);

    float Clock = 0; // seconds since this rider started driving
    float Mark = 0; // when the current step began
    int32 Step = 0;
    bool bCut = false;
    bool bHarmony = false;
    float LeadPitch = 0;
    TArray<FString> Refusals, ServerRefusals;
    float NextEncore = 0;
    bool bEncoreHeld = false;

    // Watching.
    TArray<FNeighSighting> Seen;
    int32 Voiced = 0;
    float Drawn = 0;
    float LastCallAt = -1;
    bool bLetGoSeen = false;
    float LetGoDrawn = 0;
    float LetGoAt = 0;
    uint16 LetGoSerial = 0;
};

UCLASS()
class UNeighProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UNeighProbeFeature() { ProbeClass = UNeighProbe::StaticClass(); }
};
