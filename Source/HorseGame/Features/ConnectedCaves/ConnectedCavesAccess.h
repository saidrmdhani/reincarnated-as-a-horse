#pragma once

#include "CoreMinimal.h"
#include "Features/ConnectedCaves/CaveReconstruction.h"
#include "Features/GenerationField/GenerationField.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "ConnectedCavesAccess.generated.h"

class UProceduralMeshComponent;

// Locally rebuilt from the same field on every peer. Ground collision is owned by the generation
// field; these meshes provide the chamber roof, closed end and stream-bank barrier.
UCLASS(NotPlaceable)
class HORSEGAME_API AConnectedCavesAccess : public AActor
{
    GENERATED_BODY()
public:
    AConnectedCavesAccess();
    void Build(const connectedcaves::CaveReconstruction& Cave);
private:
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> Rock;
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> Water;
};

// Explicitly opt in alongside ConnectedCaves, GenerationField and PlanetGround. A suitable level
// without the Entry arena floor and a field at least 630 m long and 18 m wide are required.
UCLASS()
class HORSEGAME_API UConnectedCavesAccessFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
private:
    bool Fill(genfield::Field& Next);
    void InstallRoof();
    FGenerationFieldSource Previous;
    std::shared_ptr<const connectedcaves::ReconstructedGround> Built;
    std::shared_ptr<const genfield::Ground> BuiltOn;
    uint64 SnapshotDigest = 0;
    TArray<double> BuiltLayout;
    FIntPoint BuiltPatches = FIntPoint::ZeroValue;
    bool bInstallQueued = false;
    bool bOwnsSource = false;
    UPROPERTY() TObjectPtr<AConnectedCavesAccess> Access;
};
