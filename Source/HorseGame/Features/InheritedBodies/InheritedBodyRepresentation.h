#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InheritedBodyRepresentation.generated.h"

class UProceduralMeshComponent;
class UTextRenderComponent;

// A local presentation for one authoritative individual. The caller must own
// the individual, replicate its identity/state, and supply a checked ground
// contact in world coordinates; no placement is inferred from aggregate density.
// Each peer creates its own presentation and removes it on coarsening/death.
UCLASS(NotPlaceable, Transient)
class HORSEGAME_API AInheritedBodyRepresentation : public AActor
{
    GENERATED_BODY()
public:
    AInheritedBodyRepresentation();

    // Returns false and hides the body for invalid input or an absent/dead
    // individual. Yaw is degrees around the vertical axis, ground is in cm.
    bool ApplyObservation(uint64 IndividualId, bool bAlive, int32 Origin, int32 Genes,
                          const FVector& Ground, float Yaw);
    void ClearObservation();
    uint64 GetObservedId() const { return ObservedId; }

private:
    UPROPERTY(VisibleAnywhere) TObjectPtr<UProceduralMeshComponent> BodyMesh;
    UPROPERTY(VisibleAnywhere) TObjectPtr<UTextRenderComponent> Caption;
    int32 BuiltGenes = -1;
    uint64 ObservedId = 0;
};
