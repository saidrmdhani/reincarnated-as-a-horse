#pragma once

#include "Components/ActorComponent.h"
#include "Features/Weather/HorseWeathering.h"
#include "Features/Weather/RideAudio.h"
#include "Soundscape.generated.h"

class UAudioComponent;
class USoundAttenuation;
class USoundBase;

// Rendered clients: hoofbeats that match what each hoof lands on, and beds of wind and rain that
// follow the weather. Thunder answers each lightning flash after the light has travelled.
UCLASS()
class HORSEGAME_API USoundscape : public UActorComponent
{
    GENERATED_BODY()
public:
    USoundscape();
    virtual void OnRegister() override;
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick) override;

    // Three takes for each Weather::ESurface, in order.
    UPROPERTY()
    TArray<TObjectPtr<USoundBase>> Hooves;
    UPROPERTY()
    TObjectPtr<USoundBase> Wind;
    UPROPERTY()
    TObjectPtr<USoundBase> Rain;
    UPROPERTY()
    TObjectPtr<USoundBase> Thunder;
    UPROPERTY()
    TObjectPtr<USoundBase> Creek;

    UPROPERTY()
    TObjectPtr<USoundBase> RushSound;
    UPROPERTY()
    TArray<TObjectPtr<USoundBase>> Birds;
    UPROPERTY()
    TArray<TObjectPtr<USoundBase>> Breaths;
    UPROPERTY()
    TObjectPtr<USoundBase> Recovery;

    // Places a looping water bed (a creek, a weir) that fades with distance. Returns the playing
    // component (null without a soundscape or creek sound) so a caller can retune or stop it.
    static UAudioComponent* AddWater(UWorld* World, const FVector& Where, float Radius, float Volume = 0.7f, float Pitch = 1.f);

    // A short, spatialized contact sound for a successful rear kick. Does nothing on
    // a dedicated server or when the weather soundscape is not available.
    static void KickContact(UWorld* World, const FVector& Where);

private:
    void Hoofbeat(const UHorseWeathering::FPlant& Plant);

    UPROPERTY()
    TObjectPtr<USoundAttenuation> Near;
    UPROPERTY()
    TObjectPtr<UAudioComponent> WindBed;
    UPROPERTY()
    TObjectPtr<UAudioComponent> RainBed;

    UPROPERTY()
    TObjectPtr<UAudioComponent> RushBed;
    TWeakObjectPtr<AHorseRunner> Listener;
    Weather::FRideAudio Ride;
    int32 LastBird = INDEX_NONE;
    int32 Breath = 0;

    FDelegateHandle Listening;
    float LastFlash = 0;
    float ThunderIn = -1;
    int32 LastHoof = INDEX_NONE;
    int32 LastKick = INDEX_NONE;
    FRandomStream Random{29};
};
