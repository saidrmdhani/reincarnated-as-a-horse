#pragma once
#include "CoreMinimal.h"
#include "Foundation/PastureProbe.h"
#include "GameFramework/Actor.h"
#include "PlanetFeature.generated.h"

namespace planet { struct World; }

UCLASS()
class APlanetAtlas : public AActor
{
    GENERATED_BODY()
public:
    APlanetAtlas();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
    bool Build();
    // Read-only access to the atlas' current simulation for opt-in observers.
    const planet::World* GetModel() const { return Model.Get(); }
    int32 GetCompletedStep() const { return CompletedStep; }
    UPROPERTY(Replicated)
    int32 Seed = 73;
    UPROPERTY(Replicated)
    int32 Site = INDEX_NONE;
    UPROPERTY(Replicated)
    bool bBuilt = false;
private:
    TSharedPtr<planet::World> Model;
    FQuat Orientation = FQuat::Identity;
    FString SavePath;
    TArray<int32> Builds;
    void SaveSession();
    void AdvanceModel();
    float Accumulator = 0;
    UPROPERTY(Replicated)
    int32 CompletedStep = 120;
    void DrawSurface();
};

UCLASS()
class UPlanetAction : public UActorComponent
{
    GENERATED_BODY()
public:
    UPlanetAction();
    virtual void TickComponent(float Dt, ELevelTick Type, FActorComponentTickFunction* Fn) override;
    UFUNCTION(Server, Reliable)
    void ServerBuild();
    UFUNCTION(Client, Reliable)
    void ClientResult(bool Accepted);
    int32 Replies = 0;
    int32 AcceptedCount = 0;
};

UCLASS()
class UPlanetFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void HorseReady(AHorseRunner& Horse) override;
};

UCLASS()
class UPlanetProbe : public UPastureProbe
{
    GENERATED_BODY()
    virtual void Drive(AHorseRunner& Self,float Dt) override;
    bool bSent = false;
    bool bChecked = false;
};

UCLASS()
class UPlanetProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UPlanetProbeFeature() { ProbeClass = UPlanetProbe::StaticClass(); }
};
