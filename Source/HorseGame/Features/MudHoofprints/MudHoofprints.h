#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "MudHoofprints.generated.h"

class UInstancedStaticMeshComponent;
class UStaticMeshComponent;

// Persistent state, replicated rather than replaying a splash to joining players.
UCLASS()
class UMudCoat : public UActorComponent
{
    GENERATED_BODY()
public:
    UMudCoat();
    void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
    void BeginPlay() override;
    void Stain();
    void Clear();
    bool IsStained() const { return bStained; }
private:
    UPROPERTY(ReplicatedUsing=OnRep_Stained) bool bStained = false;
    UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Mark;
    UFUNCTION() void OnRep_Stained();
};

UCLASS()
class AMudPatch : public AActor
{
    GENERATED_BODY()
public:
    AMudPatch();
    void BeginPlay() override;
    void Tick(float DeltaSeconds) override;
    void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
    void ResetMud();
private:
    UPROPERTY(ReplicatedUsing=OnRep_Prints) TArray<FVector_NetQuantize10> Prints;
    UPROPERTY(Transient) TObjectPtr<UInstancedStaticMeshComponent> PrintMeshes;
    UPROPERTY(Transient) TObjectPtr<UInstancedStaticMeshComponent> SplashMeshes;
    double SplashUntil = 0;
    struct FVisit { bool bInside = false; double EntrySpeed = 0, LastSpeed = 0, LastPrint = -100; bool bSplashed = false, bRightPrint = false; FVector LastDirection = FVector::ZeroVector; };
    TMap<TWeakObjectPtr<AHorseRunner>, FVisit> Visits;
    UFUNCTION() void OnRep_Prints();
    UFUNCTION(NetMulticast, Unreliable) void Splash(FVector_NetQuantize10 Position);
    UFUNCTION(NetMulticast, Reliable) void ClearSplash();
};

UCLASS()
class UMudHoofprintsFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    void HorseReady(AHorseRunner& Horse) override;
    void OnWorldBeginPlay(UWorld& World) override;
    static void ResetField(UWorld& World);
};
