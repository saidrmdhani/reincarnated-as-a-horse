#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Foundation/PastureFeature.h"
#include "ConnectedCavesFeature.generated.h"

// The latest server measurement under this horse. It describes a column of the simulated
// underground, not a mapped entrance, walkable cave, or collision mesh.
USTRUCT()
struct FConnectedCaveReading
{
    GENERATED_BODY()

    UPROPERTY() uint32 Sequence = 0;
    // 0: no request; 1: measured; 2: invalid depth; 3: no planet field; 4: out of field.
    UPROPERTY() uint8 Status = 0;
    UPROPERTY() FVector Location = FVector::ZeroVector;
    UPROPERTY() int32 SnapshotStep = 0;
    UPROPERTY() double DepthMetres = 0;
    UPROPERTY() double SurfaceZ = 0;
    UPROPERTY() bool bPassage = false;
    UPROPERTY() bool bVoid = false;
    UPROPERTY() bool bSaturated = false;
    UPROPERTY() bool bStream = false;
    UPROPERTY() double CeilingDepth = 0;
    UPROPERTY() double FloorDepth = 0;
    UPROPERTY() double Discharge = 0;
};

// A server-authoritative measurement request attached to each horse. The request contains only
// depth: position always comes from the server's horse. The latest answer replicates to late joins.
UCLASS(ClassGroup=(HorseGame))
class HORSEGAME_API UConnectedCavesRider : public UActorComponent
{
    GENERATED_BODY()
public:
    UConnectedCavesRider();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    UFUNCTION(Server, Reliable)
    void ServerInspect(double DepthMetres);

    const FConnectedCaveReading& GetReading() const { return Reading; }

private:
    UPROPERTY(ReplicatedUsing = OnRep_Reading)
    FConnectedCaveReading Reading;

    UFUNCTION()
    void OnRep_Reading();
};

// Opt in on server and clients with GenerationField,PlanetGround,ConnectedCaves.
UCLASS()
class HORSEGAME_API UConnectedCavesFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void HorseReady(AHorseRunner& Horse) override;
};
