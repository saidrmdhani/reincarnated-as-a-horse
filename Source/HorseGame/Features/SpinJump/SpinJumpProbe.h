#pragma once

#include "Foundation/PastureProbe.h"
#include "SpinJumpProbe.generated.h"

class UNaqeebMesh;

// One jump as a probe saw it.
struct FSpinJumpSighting
{
    float Rise = 0; // highest capsule rise above the takeoff floor, cm
    float Spin = 0; // largest head angle the component reported, degrees
    float Turn = 0; // largest turn of the posed Head bone from its rest rotation, degrees
};

// The rider gallops and double-taps for a high jump, then taps too late for an ordinary jump,
// then asks the server for a boost on the ground. Each client checks its own heights and
// refusals, and that the other horse's high jump, spin and posed head turn reach it.
UCLASS()
class USpinJumpProbe : public UPastureProbe
{
    GENERATED_BODY()
protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;
    virtual void Watch(AHorseRunner& Peer, float DeltaTime) override;

private:
    void Track(const AHorseRunner& Horse, float Spin, float Turn, float DeltaTime);

    TArray<FSpinJumpSighting> Jumps;
    FString LateReason;
    float GroundZ = 0;
    float GroundedFor = 0;
    float Clock = 0; // seconds since this rider started driving
    int32 Step = 0;
    bool bInJump = false, bHaveGround = false;
};

UCLASS()
class USpinJumpProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    USpinJumpProbeFeature() { ProbeClass = USpinJumpProbe::StaticClass(); }
};
