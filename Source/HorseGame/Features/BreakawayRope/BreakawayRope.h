#pragma once
#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "BreakawayRope.generated.h"

class AHorseRunner;
class UProceduralMeshComponent;

// Optional experiment. Input belongs to the integrating feature; these actions can
// also be driven by multiplayer probes through the same owning component.
UCLASS()
class UBreakawayRopeComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UBreakawayRopeComponent();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
    void SelectSelf();
    void SelectNearest();
    void ToggleConsent();
    void Release();
    // Authority-side release is synchronous, so rescue can move an endpoint safely.
    void ReleaseNow();
    bool IsOffering() const { return bOffering; }
    bool HasPending() const { return IsValid(Pending); }
    FString Feedback() const;
private:
    UPROPERTY(Replicated)
    bool bOffering = false;
    UPROPERTY(Replicated) TObjectPtr<AActor> Pending;
    int32 PendingSlot = INDEX_NONE;
    uint32 PendingEpoch = 0;
    uint32 ObservedEpoch = 0;
    double PendingUntil = 0;
    FString LastFeedback;
    double FeedbackUntil = 0;
    void SyncEpoch(uint32 Epoch);
    UFUNCTION(Server, Reliable) void ServerSelect(bool bSelf, uint32 Epoch);
    UFUNCTION(Server, Reliable) void ServerConsent(uint32 Epoch);
    UFUNCTION(Server, Reliable) void ServerRelease();
    UFUNCTION(Client, Reliable) void ClientFeedback(const FString& Message);
};

UCLASS(NotPlaceable)
class ABreakawayRope : public AActor
{
    GENERATED_BODY()
public:
    ABreakawayRope();
    virtual void BeginPlay() override;
    virtual void Tick(float Delta) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
    void Init(AHorseRunner& OwnerHorse, AActor& A, int32 SlotA, AActor& B, int32 SlotB);
    bool Involves(const AHorseRunner& Horse) const;
    bool HasEndpoint(const AActor& Actor) const { return EndA == &Actor || EndB == &Actor; }
private:
    UPROPERTY(Replicated) TObjectPtr<AActor> EndA;
    UPROPERTY(Replicated) TObjectPtr<AActor> EndB;
    UPROPERTY(Replicated) TObjectPtr<AHorseRunner> Maker;
    UPROPERTY(Replicated) int32 SlotA = 0;
    UPROPERTY(Replicated) int32 SlotB = 0;
    UPROPERTY() TArray<TObjectPtr<UProceduralMeshComponent>> Segments;
    TMap<TWeakObjectPtr<AHorseRunner>, uint32> Epochs;
    FVector Point(AActor* Actor, int32 Slot) const;
    bool EndpointValid(AActor* Actor, int32 Slot) const;
    void Pull(AActor* Actor, FVector Force, FVector At) const;
};

UCLASS()
class UBreakawayRopeFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void HorseReady(AHorseRunner& Horse) override;
    static void ReleaseAll(UWorld& World);
    static void ReleaseFor(AActor& Endpoint);
};
