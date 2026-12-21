#include "Features/Weather/Soundscape.h"
#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "Features/Weather/WeatherState.h"
#include "GameFramework/WorldSettings.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"

USoundscape::USoundscape()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickInterval = 0.05f;
}

void USoundscape::OnRegister()
{
    Super::OnRegister();
    if (Near)
        return;
    // Close enough to hear a friend's hooves across the bridge, gone by the far bank.
    Near = NewObject<USoundAttenuation>(this);
    Near->Attenuation.bAttenuate = true;
    Near->Attenuation.bSpatialize = true;
    Near->Attenuation.AttenuationShape = EAttenuationShape::Sphere;
    Near->Attenuation.AttenuationShapeExtents = FVector(250);
    Near->Attenuation.FalloffDistance = 3200;
    auto Bed = [&](USoundBase* Sound, const TCHAR* Name)
    {
        if (!Sound)
            return (UAudioComponent*)nullptr;
        auto* Audio = NewObject<UAudioComponent>(GetOwner(), Name);
        Audio->SetSound(Sound);
        Audio->bAllowSpatialization = false;
        Audio->bAutoActivate = false;
        Audio->SetVolumeMultiplier(0.001f);
        Audio->RegisterComponent();
        Audio->Play();
        return Audio;
    };
    WindBed = Bed(Wind, TEXT("WindBed"));
    RainBed = Bed(Rain, TEXT("RainBed"));
    if (auto* Wear = UHorseWeathering::Find(GetWorld()))
        Listening = Wear->Planted.AddUObject(this, &USoundscape::Hoofbeat);
}

void USoundscape::Hoofbeat(const UHorseWeathering::FPlant& Plant)
{
    if (Hooves.Num() < 18)
        return;
    Weather::FNow Now;
    Weather::Now(GetWorld(), Now);
    Weather::ESurface Surface = Plant.Surface;
    // Snow muffles soft ground; the bridge and the stream keep their own voices.
    if (Now.Ground.Snow > 0.3f && (Surface == Weather::ESurface::Grass || Surface == Weather::ESurface::Trail))
        Surface = Weather::ESurface::Snow;
    const int32 First = int32(Surface) * 3;
    // Skip the last sample without biasing the other two.
    const bool bSameSurface = LastHoof >= First && LastHoof < First + 3;
    int32 Index = First + Random.RandRange(0, bSameSurface ? 1 : 2);
    if (bSameSurface && Index >= LastHoof)
        ++Index;
    LastHoof = Index;
    USoundBase* Sound = Hooves[Index];
    if (!Sound)
        return;
    const float Pace = FMath::Clamp(Plant.Speed / 900.f, 0.f, 1.f);
    // Wet ground is softer and duller; a landing hits harder.
    float Volume = (0.44f + 0.42f * Pace) * (Plant.bHeavy ? 1.22f : 1.f) * Random.FRandRange(.89f, 1.f);
    if (Surface == Weather::ESurface::Trail || Surface == Weather::ESurface::Grass)
        Volume *= 1 - 0.3f * Now.Ground.Wet;
    const float Pitch = Random.FRandRange(0.96f, 1.04f) * (Plant.bHeavy ? 0.9f : 1.f);
    UGameplayStatics::PlaySoundAtLocation(GetWorld(), Sound, Plant.Hoof, Volume, Pitch, 0, Near);
}

void USoundscape::KickContact(UWorld* World, const FVector& Where)
{
    auto* Settings = World ? World->GetWorldSettings() : nullptr;
    auto* Scape = Settings ? Settings->FindComponentByClass<USoundscape>() : nullptr;
    constexpr int32 First = int32(Weather::ESurface::Trail) * 3;
    if (!Scape || Scape->Hooves.Num() < First + 3 || !Scape->Near)
        return;

    // Reuse the softer trail takes, but keep a kick lower than an ordinary step.
    // Avoid an immediate repeat when friends kick a toy back and forth.
    int32 Take = Scape->Random.RandRange(0, Scape->LastKick == INDEX_NONE ? 2 : 1);
    if (Scape->LastKick != INDEX_NONE && Take >= Scape->LastKick)
        ++Take;
    Scape->LastKick = Take;
    if (USoundBase* Sound = Scape->Hooves[First + Take])
        UGameplayStatics::PlaySoundAtLocation(World, Sound, Where, .68f, Scape->Random.FRandRange(.86f, .94f), 0, Scape->Near);
}

void USoundscape::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(DeltaTime, TickType, Tick);
    Weather::FNow Now;
    if (!Weather::Now(GetWorld(), Now))
        return;
    if (WindBed)
        WindBed->SetVolumeMultiplier(FMath::Max(0.001f, 0.12f + 0.55f * Now.Air.Wind + 0.25f * FMath::Clamp(Now.WindStrength - 1, 0.f, 1.f)));
    if (RainBed)
        RainBed->SetVolumeMultiplier(FMath::Max(0.001f, 0.9f * Now.Air.Rain + 0.15f * Now.Ground.Drip * (1 - Now.Air.Rain)));
    // Thunder follows each strike after the light has crossed the valley.
    if (Now.Flash > 0.5f && LastFlash <= 0.5f && ThunderIn < 0)
        ThunderIn = Random.FRandRange(0.7f, 2.6f);
    LastFlash = Now.Flash;
    if (ThunderIn >= 0 && (ThunderIn -= DeltaTime) < 0 && Thunder)
        UGameplayStatics::PlaySound2D(GetWorld(), Thunder, Random.FRandRange(0.6f, 1.f), Random.FRandRange(0.85f, 1.1f));
}

UAudioComponent* USoundscape::AddWater(UWorld* World, const FVector& Where, float Radius, float Volume, float Pitch)
{
    auto* Settings = World ? World->GetWorldSettings() : nullptr;
    auto* Scape = Settings ? Settings->FindComponentByClass<USoundscape>() : nullptr;
    if (!Scape)
        return nullptr;
    USoundBase* Creek = Scape->Creek;
    if (!Creek)
        return nullptr;
    auto* Attenuation = NewObject<USoundAttenuation>(Scape);
    Attenuation->Attenuation.bAttenuate = Attenuation->Attenuation.bSpatialize = true;
    Attenuation->Attenuation.AttenuationShapeExtents = FVector(Radius * 0.25f);
    Attenuation->Attenuation.FalloffDistance = Radius;
    return UGameplayStatics::SpawnSoundAtLocation(World, Creek, Where, FRotator::ZeroRotator, Volume, Pitch, 0, Attenuation);
}
