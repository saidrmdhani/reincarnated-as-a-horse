#pragma once

#include "Components/ActorComponent.h"
#include "CoreMinimal.h"
#include "PaddockMotion.generated.h"

class UInstancedStaticMeshComponent;

namespace PaddockMotion
{
// Rendering peers of the dressed Paddock: grass parts around every horse and its wake, cloud shadows
// cross the field under the clear sky, and a few petals and leaves drift off the flowers and trees.
// All cosmetic, derived on each peer from what it already sees; nothing replicates.
void Install(UWorld& World);

// Fair-weather cloud shade for the Paddock (Weather::SetFairShade).
constexpr float FairShade = 0.36f;

// One drifting petal or leaf, pure so its flight can be tested without a world.
struct FMote
{
    FVector At = FVector::ZeroVector;
    FVector Velocity = FVector::ZeroVector;
    float Age = 0, Life = 0, Phase = 0, Ground = 0;
    bool bLeaf = false;

    bool Alive() const { return Age < Life; }
    // Carried downwind, fluttering and sinking. Dies on landing or at the end of its life.
    void Step(const FVector2D& WindDir, float WindStrength, float Dt);
    // Scale from 0 to 1: grows in, shrinks away at the end.
    float Size() const;
};
} // namespace PaddockMotion

// A small fixed pool of petals and leaves, each launched rarely from a flower patch or a broadleaf
// crown near the camera and carried by the shared wind. Three tiny instanced batches, no actors.
UCLASS()
class UPaddockDrift : public UActorComponent
{
    GENERATED_BODY()
public:
    UPaddockDrift();
    virtual void BeginPlay() override;
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

    static constexpr int32 PerKind = 6;
    // Launches per second across the whole pool.
    static constexpr float Rate = 0.9f;

private:
    void Gather();

    enum EKind : uint8
    {
        White,
        Yellow,
        Leaf,
        KindCount
    };
    struct FSource
    {
        FVector At;
        EKind Kind;
    };
    TArray<FSource> Sources;
    PaddockMotion::FMote Motes[KindCount][PerKind];
    float GatherIn = 2, Launch = 0, Searched = 0;
    FRandomStream Random;

    UPROPERTY()
    TObjectPtr<UInstancedStaticMeshComponent> Batches[KindCount];
};
