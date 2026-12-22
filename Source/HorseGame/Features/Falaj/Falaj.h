#pragma once

#include "Components/ActorComponent.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "Falaj.generated.h"

class UProceduralMeshComponent;
class UTextRenderComponent;

UCLASS()
class AFalaj : public AActor
{
    GENERATED_BODY()
public:
    AFalaj();
    static AFalaj* Find(UWorld& World);
    FVector GateApproach() const;
    FVector WheelApproach() const;
    bool CanOperate(const class AHorseRunner& Horse) const;
    void Operate(AHorseRunner& Horse);
    bool PowersWheel() const { return bWheelOutlet; }
    FQuat WheelRotation() const;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;

private:
    UPROPERTY(ReplicatedUsing=OnRep_Outlet)
    bool bWheelOutlet = false;

    UPROPERTY(Replicated)
    double ChangedAt = 0;

    UPROPERTY(Replicated)
    double HeldAngle = 0;

    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Works;

    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Wheel;

    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Gates;

    UPROPERTY()
    TObjectPtr<UTextRenderComponent> Prompt;

    UFUNCTION()
    void OnRep_Outlet();

    void Build();
    double AngleAt(double Now) const;
};

UCLASS()
class UFalajRider : public UActorComponent
{
    GENERATED_BODY()
public:
    UFalajRider();
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTick) override;

    // The input handler and the multiplayer riding probe send the same request.
    UFUNCTION(Server, Reliable)
    void ServerOperate();
};

UCLASS()
class UFalajFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    UFalajFeature() { bEnabledByDefault = true; }
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void HorseReady(AHorseRunner& Horse) override;
};
