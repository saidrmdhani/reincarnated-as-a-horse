#pragma once

#include "CoreMinimal.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "PaddockToys.generated.h"

class UBoxComponent;
class AHorseRunner;

UENUM()
enum class EPaddockToy : uint8 { Bale, Cart, Plank };

UCLASS(NotPlaceable)
class HORSEGAME_API APaddockToy : public AActor
{
    GENERATED_BODY()
public:
    APaddockToy();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    UPROPERTY(Replicated)
    EPaddockToy Kind = EPaddockToy::Bale;
    UPROPERTY(Replicated)
    int32 Number = 1;

    virtual int32 GripCount() const;
    FVector GripPoint(int32 Slot) const;
    AHorseRunner* Holder(int32 Slot) const;
    bool TakeGrip(int32 Slot, AHorseRunner* Horse);
    void DriveGrip(AHorseRunner* Horse, FVector Muzzle);
    void ReleaseGrip(AHorseRunner* Horse);
    virtual void Kick(FVector Impulse, FVector Contact);
    virtual bool Rescue();
    virtual void ResetToy();
    virtual bool CountsAsBalanceBale() const { return Kind == EPaddockToy::Bale; }

private:
    UPROPERTY()
    TObjectPtr<UBoxComponent> Body;
    UPROPERTY(Replicated)
    TObjectPtr<AHorseRunner> Mouth;
    UPROPERTY(Replicated)
    TObjectPtr<AHorseRunner> Brake;
    UPROPERTY()
    TArray<TObjectPtr<USceneComponent>> Wheels;

    FTransform Home;
    FVector PreviousPosition = FVector::ZeroVector;
    double Tilt = 0, Rate = 0, WheelAngle = 0;
    TMap<TWeakObjectPtr<AActor>, double> Falling;
    TSet<TWeakObjectPtr<AActor>> Supported;
    double LastLaunch = -1;
    void BuildCart();
    void Rock(float DeltaSeconds);
    bool ReturnClear(bool bLost);
    void Place(const FTransform& Where);
};

UCLASS()
class UPaddockToysFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void HorseReady(AHorseRunner& Horse) override;
};
