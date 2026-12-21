#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/NetSerialization.h"
#include "Foundation/PastureFeature.h"
#include "ConsentingPassengers.generated.h"

class AHorseRunner;
class UTextRenderComponent;

UCLASS()
class UConsentingPassengersComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UConsentingPassengersComponent();
    void BeginPlay() override;
    void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    void EndPlay(const EEndPlayReason::Type Reason) override;
    void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Props) const override;

    // Called on the owning player by the Paddock input layer.
    void ToggleOffer();
    void ToggleJoin();
    void GetFree();
    // Authority only. Break links before rescue or a field reset moves either horse.
    void ReleaseNow(bool bNotifyLanding = true);
    bool IsOffering() const { return bOffering; }
    AHorseRunner* CarrierHorse() const { return Carrier.Get(); }
    AHorseRunner* PassengerHorse() const { return Passenger.Get(); }

private:
    UPROPERTY(ReplicatedUsing=OnRep_Carrier)
    TObjectPtr<AHorseRunner> Carrier;
    UPROPERTY(Replicated)
    TObjectPtr<AHorseRunner> Passenger;
    UPROPERTY(ReplicatedUsing=OnRep_Offer)
    bool bOffering = false;
    UPROPERTY(ReplicatedUsing=OnRep_Carrier)
    bool bPendingLanding = false;
    uint32 JoinedEpoch = 0, CarrierEpoch = 0, OfferEpoch = 0;
    double NextJoin = 0, NextLanding = 0;
    bool bServerMounted = false, bLandingMove = false, bFindingLanding = false;
    UPROPERTY(Transient) TObjectPtr<UTextRenderComponent> OfferMarker;
    FVector LastCarrierLocation = FVector::ZeroVector;

    UFUNCTION(Server, Reliable)
    void ServerOffer(uint32 Epoch);
    UFUNCTION(Server, Reliable)
    void ServerJoin(uint32 Epoch);
    UFUNCTION(Server, Reliable)
    void ServerFree();
    UFUNCTION()
    void OnRep_Carrier();
    UFUNCTION()
    void OnRep_Offer();
    UFUNCTION(Client, Reliable)
    void ClientLanded(FVector_NetQuantize10 Location, float Yaw);
    void Leave(bool bNotifyLanding = true);
    bool Land(AHorseRunner& Horse);
    int Depth() const;
    int Height() const;
};

UCLASS()
class UConsentingPassengersFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    void HorseReady(AHorseRunner& Horse) override;
};
