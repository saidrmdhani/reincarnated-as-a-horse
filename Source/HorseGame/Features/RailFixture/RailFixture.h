#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Foundation/PastureFeature.h"
#include "Foundation/PastureProbe.h"
#include "Features/RailFixture/RailRules.h"
#include "RailFixture.generated.h"

class UStaticMeshComponent;

// The agreed first rail. Every slice that places, scores or leads to a rail uses this actor.
//
// Rail space: the origin is on the ground under the middle of the rail. +X is the forward crossing
// direction, Y runs along the rail and Z is up. A rail that the server spawns or a level contains
// is the same on every peer. Ownership and scoring stay outside this class.
namespace PastureRail
{
// Plain C++ in RailRules.h, tested natively with Tools/check Foundation.
inline constexpr float Length = rail::kLength;       // along Y
inline constexpr float Height = rail::kHeight;       // top of the box above the ground
inline constexpr float Thickness = rail::kThickness; // along X

// Where the RailFixture feature spawns the shared test rail, 18 m ahead of the player starts.
HORSEGAME_API FTransform FixedTransform();

HORSEGAME_API FVector ToRailSpace(const FTransform& Rail, const FVector& World);

// Rail-space X range for a horse's centre at takeoff that carries its capsule over the rail with
// Margin to spare, assuming a level approach at Speed. Unset when no takeoff point works.
HORSEGAME_API TOptional<FVector2f> TakeoffWindow(float Speed, float JumpZVelocity, float GravityZ, float CapsuleRadius, float Margin);
} // namespace PastureRail

UCLASS()
class HORSEGAME_API ARailFixture : public AActor
{
    GENERATED_BODY()
public:
    ARailFixture();

    FVector ToRailSpace(const FVector& World) const { return PastureRail::ToRailSpace(GetActorTransform(), World); }

private:
    UPROPERTY(VisibleAnywhere)
    TObjectPtr<UStaticMeshComponent> Box;
};

// -PastureFeatures=RailFixture spawns one rail at PastureRail::FixedTransform() on the server.
UCLASS()
class HORSEGAME_API URailFixtureFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;
};

// Two-client proof that the fixture can be cleared at a gallop with the current movement.
// Run with: Tools/test-server.sh RailFixture RailJumpProbe
UCLASS()
class HORSEGAME_API URailJumpProbe : public UPastureProbe
{
    GENERATED_BODY()
protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;
    virtual void Watch(AHorseRunner& Peer, float DeltaTime) override;

    // False for the failure case: gallop straight into the rail.
    bool bJump = true;

private:
    float Lane = 0;
    float JumpedAt = -1;
    bool bApproached = false;
    float HighestOver = -1;
};

// Failure case: a horse that gallops at the rail without jumping stops in front of it.
// Run with: Tools/test-server.sh RailFixture RailBlockProbe
UCLASS()
class HORSEGAME_API URailBlockProbe : public URailJumpProbe
{
    GENERATED_BODY()
public:
    URailBlockProbe() { bJump = false; }
};

UCLASS()
class HORSEGAME_API URailBlockProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    URailBlockProbeFeature() { ProbeClass = URailBlockProbe::StaticClass(); }
};

UCLASS()
class HORSEGAME_API URailJumpProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    URailJumpProbeFeature() { ProbeClass = URailJumpProbe::StaticClass(); }
};
