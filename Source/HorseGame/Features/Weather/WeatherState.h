#pragma once

#include "Components/ActorComponent.h"
#include "Features/Weather/WeatherModel.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Info.h"
#include "WeatherState.generated.h"

class UMaterialInterface;
class UMaterialParameterCollection;
class UStaticMesh;

// The shared intent the server replicates. Everything visible is rebuilt locally from it.
USTRUCT()
struct FWeatherCue
{
    GENERATED_BODY()

    UPROPERTY()
    uint8 From = 0;
    UPROPERTY()
    uint8 To = 0;
    UPROPERTY()
    double Start = 0;
    UPROPERTY()
    float Blend = 0;
    // Hour of the day at HourStart, or negative to keep the level's own sun.
    UPROPERTY()
    float Hour = -1;
    // Real seconds per in-game day. Zero holds the hour.
    UPROPERTY()
    float DayLength = 0;
    UPROPERTY()
    double HourStart = 0;
    // Bumped by every change so clients rebuild their ground state.
    UPROPERTY()
    int32 Serial = 0;

    Weather::FCue Sky() const { return {Weather::EPreset(From), Weather::EPreset(To), Start, Blend}; }
    float HourAt(double Time) const;
};

// One per world, spawned by the server and relevant to everyone.
UCLASS()
class HORSEGAME_API AWeatherState : public AInfo
{
    GENERATED_BODY()
public:
    AWeatherState();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    virtual void Tick(float DeltaSeconds) override;

    static AWeatherState* Find(const UWorld* World);

    // Server only. Turns the sky toward a preset over Blend seconds, starting from the current air.
    void SetPreset(Weather::EPreset Preset, float Blend);
    void SetHour(float Hour, float DayLength);

    UPROPERTY(Replicated)
    FWeatherCue Cue;

    // Server only: wander through a believable sequence of weather on its own.
    bool bCycle = false;

private:
    double NextTurn = 0;
    int32 CycleStep = 0;
};

// Lets the owning player ask the server for weather from the console (horse.Weather Rain 30).
UCLASS()
class UWeatherRemote : public UActorComponent
{
    GENERATED_BODY()
public:
    UFUNCTION(Server, Reliable)
    void ServerSetWeather(uint8 Preset, float Blend);

    UFUNCTION(Server, Reliable)
    void ServerSetHour(float Hour, float DayLength);
};

// Weather for every map. Clear weather leaves a level's authored light untouched.
//   Server: -Weather=Rain -WeatherBlend=40 -WeatherCycle -Hour=17.5 -DayLength=900
//   Console on any peer: horse.Weather <Preset> [BlendSeconds], horse.Hour <Hour> [DayLength]
UCLASS()
class HORSEGAME_API UWeatherFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    UWeatherFeature();
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void HorseReady(AHorseRunner& Horse) override;

    UPROPERTY()
    TObjectPtr<UMaterialParameterCollection> Climate;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> CloudShade;
    UPROPERTY()
    TObjectPtr<UStaticMesh> Precipitation;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> RainMaterial;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> SnowMaterial;
    UPROPERTY()
    TObjectPtr<UStaticMesh> Overcast;
    UPROPERTY()
    TObjectPtr<UStaticMesh> Hoofprint;
    // Hoofbeats, three takes per surface, then the Wind, Rain, Thunder and Creek beds.
    UPROPERTY()
    TArray<TObjectPtr<class USoundBase>> Sounds;
};

namespace Weather
{
// The weather this peer is currently showing. Valid on rendered clients once the director runs;
// elsewhere it falls back to the replicated cue. Returns false if the world has no weather.
struct FNow
{
    FAir Air;
    FGround Ground;
    FVector2D WindDir = FVector2D(1, 0);
    float WindStrength = 0;
    float WindClock = 0; // seconds that run faster in strong wind; see WindClockAt
    float Flash = 0;
    float Daylight = 1;
};
HORSEGAME_API bool Now(const UWorld* World, FNow& Out);

// The moving air at a place, cm/s: the same gust fronts that bend the grass there. See Gust.h.
HORSEGAME_API FVector WindAt(const FNow& Now, const FVector& Place);

// Optional physical sky from another feature (LocalSky), applied by the director on rendered peers.
// While inactive, the default, the director keeps its own hour model, wind and fog unchanged.
struct FSkyInputs
{
    bool bActive = false;
    float SunElevation = 30; // Degrees above the horizon.
    float SunYaw = 0;        // World yaw toward the sun.
    float MoonElevation = -30;
    float MoonYaw = 0;
    float MoonLight = 0; // 0..1: lit fraction times height above the horizon.
    float Dimming = 0;   // 0..1 of the direct sun and skylight removed, as in an eclipse.
    FVector2D WindDir = FVector2D(1, 0); // World direction the wind blows toward.
    float ExtraFog = 0;                  // Added to the fog channel: haze, blowing sand, spindrift.
    FLinearColor FogTint = FLinearColor::White;
    float FogTintAmount = 0;
    float FogLimit = 0;   // When positive, the most times the weather may thicken the level's fog.
    float FlashScale = 1; // Multiplies lightning flashes.
};
// No effect where the director does not run (dedicated servers and -nullrhi clients).
HORSEGAME_API void SetSkyInputs(const UWorld* World, const FSkyInputs& Inputs);
} // namespace Weather
