#pragma once

#include "Components/ActorComponent.h"
#include "Engine/Scene.h"
#include "Features/Weather/WeatherState.h"
#include "ClimateDirector.generated.h"

class UDirectionalLightComponent;
class UExponentialHeightFogComponent;
class UPostProcessComponent;
class USkyLightComponent;
class UStaticMeshComponent;
class UWeatherFeature;

// Rendered clients only. Turns the replicated cue into everything a rider sees: the Climate parameter
// collection every weather-aware material reads, the level's sun, sky light, fog and grade, moving
// cloud shade, and rain or snow that falls around the camera. Clear weather at the level's own hour
// reproduces the authored light exactly.
UCLASS()
class UClimateDirector : public UActorComponent
{
    GENERATED_BODY()
public:
    UClimateDirector();
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick) override;

    UPROPERTY()
    TObjectPtr<UWeatherFeature> Feature;

    Weather::FNow Showing;
    bool bLive = false;
    // Set through Weather::SetSkyInputs. Inactive by default.
    Weather::FSkyInputs Inputs;

private:
    void Capture();
    // Finds the level's sun, sky and fog again if they change (another feature may spawn its own sun
    // late), and adopts any value something else wrote since our last write as the new authored one.
    void Adopt(float Dt);
    void Light(const FWeatherCue& Cue, double Time, float Dt);
    void Fall(float Dt);

    struct FAuthored
    {
        FRotator SunRotation;
        float SunIntensity = 0, SkyIntensity = 0, FogDensity = 0, FogFalloff = 0, BloomScale = 0;
        FLinearColor SunColor, SkyColor, FogColor;
        FPostProcessSettings Post;
        bool bPost = false;
    } Authored;

    TWeakObjectPtr<UDirectionalLightComponent> Sun;
    TWeakObjectPtr<USkyLightComponent> Sky;
    TWeakObjectPtr<UExponentialHeightFogComponent> Fog;

    UPROPERTY()
    TObjectPtr<UPostProcessComponent> Grade;
    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> Rain;
    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> Snow;
    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> Dome;

    struct FWritten
    {
        FRotator SunRotation;
        float SunIntensity = -1, SkyIntensity = -1, FogDensity = -1, FogFalloff = -1;
        FLinearColor SunColor, SkyColor, FogColor;
    } Written;
    float Rescan = 0, Age = 0;

    int32 Serial = -1;
    bool bCaptured = false;
    float WindClock = 0;
    float SkyRecapture = 0;
};
