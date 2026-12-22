#include "Features/Weather/ClimateDirector.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "Features/RideNaqeeb/RidingFeel.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"

namespace
{
TAutoConsoleVariable<int32> CVarDebug(TEXT("horse.WeatherDebug"), 0,
    TEXT("Show weather masks on weather-aware surfaces: 0 off, 1 families, 2 wet (red) and puddles (green), 3 snow, 4 shelter/drain/contact"));
// Light that has passed through a full overcast: grey-blue, a fraction of the sun.
const FLinearColor Overcast(0.80f, 0.86f, 1.f);
const FLinearColor Moon(0.46f, 0.58f, 1.f);
const FLinearColor Storm(0.62f, 0.68f, 0.82f);

FLinearColor Mix(const FLinearColor& A, const FLinearColor& B, float T)
{
    return FLinearColor::LerpUsingHSV(A, B, FMath::Clamp(T, 0.f, 1.f));
}

TMap<TObjectKey<UWorld>, float>& FairShades()
{
    static TMap<TObjectKey<UWorld>, float> Map;
    return Map;
}
constexpr float WindClockWrap = 3600;
} // namespace

void Weather::SetFairShade(const UWorld* World, float Amount)
{
    if (World)
        FairShades().Add(const_cast<UWorld*>(World), FMath::Clamp(Amount, 0.f, 1.f));
}

float Weather::FairShade(const UWorld* World)
{
    const float* Found = World ? FairShades().Find(const_cast<UWorld*>(World)) : nullptr;
    return Found ? *Found : 0.f;
}

float Weather::WindClockAt(double ServerTime, float Wind)
{
    return float(FMath::Fmod(FMath::Max(ServerTime, 0.) * (0.5 + 1.5 * Wind), double(WindClockWrap)));
}

UClimateDirector::UClimateDirector()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PrePhysics;
}

void UClimateDirector::Capture()
{
    bCaptured = true;
    UWorld* World = GetWorld();
    for (TActorIterator<APostProcessVolume> It(World); It; ++It)
        if (It->bUnbound && It->bEnabled)
        {
            Authored.Post = It->Settings;
            Authored.bPost = true;
            break;
        }
    Adopt(0);

    Grade = NewObject<UPostProcessComponent>(GetOwner(), TEXT("WeatherGrade"));
    Grade->bUnbound = true;
    Grade->Priority = 10;
    Grade->RegisterComponent();

    if (Feature && Feature->Precipitation)
    {
        auto Make = [&](UMaterialInterface* Material, const TCHAR* Name)
        {
            auto* Mesh = NewObject<UStaticMeshComponent>(GetOwner(), Name);
            Mesh->SetMobility(EComponentMobility::Movable);
            Mesh->SetStaticMesh(Feature->Precipitation);
            Mesh->SetMaterial(0, Material);
            Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Mesh->SetCastShadow(false);
            Mesh->bAffectDistanceFieldLighting = false;
            Mesh->SetVisibility(false);
            Mesh->RegisterComponent();
            return Mesh;
        };
        Rain = Make(Feature->RainMaterial, TEXT("RainFall"));
        Snow = Make(Feature->SnowMaterial, TEXT("SnowFall"));
        Rain->TranslucencySortPriority = Snow->TranslucencySortPriority = 10;
    }
    if (Feature && Feature->Overcast)
    {
        // A 400 m sky that follows the rider and fades in under thick cloud.
        Dome = NewObject<UStaticMeshComponent>(GetOwner(), TEXT("OvercastSky"));
        Dome->SetMobility(EComponentMobility::Movable);
        Dome->SetStaticMesh(Feature->Overcast);
        Dome->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Dome->SetCastShadow(false);
        Dome->bAffectDistanceFieldLighting = false;
        Dome->TranslucencySortPriority = -10;
        Dome->SetWorldScale3D(FVector(40));
        Dome->SetVisibility(false);
        Dome->RegisterComponent();
    }
}

void UClimateDirector::Adopt(float Dt)
{
    UWorld* World = GetWorld();
    Age += Dt;
    Rescan -= Dt;
    const bool bLost = !Sun.IsValid() || !Sun->IsVisible() || !Sky.IsValid() || !Fog.IsValid();
    if (bLost || (Rescan <= 0 && Age < 20))
    {
        Rescan = 1;
        UDirectionalLightComponent* Best = nullptr;
        for (TActorIterator<AActor> It(World); It; ++It)
        {
            TInlineComponentArray<UDirectionalLightComponent*> Lights(*It);
            for (auto* Light : Lights)
                if (Light->IsVisible() && Light->bAffectsWorld && (!Best || Light->IsUsedAsAtmosphereSunLight()))
                    Best = Light;
        }
        if (Best && Best != Sun.Get())
        {
            Sun = Best;
            Written.SunIntensity = -1; // adopt everything from the new sun
            Authored.BloomScale = Best->BloomScale;
            if (Best->Mobility != EComponentMobility::Movable)
                Best->SetMobility(EComponentMobility::Movable);
            if (Feature && Feature->CloudShade)
            {
                // Broad cloud shade drifts over the valley. Fades out at the edge of the shadow range.
                Best->SetLightFunctionMaterial(Feature->CloudShade);
                Best->SetLightFunctionFadeDistance(40000);
                Best->DisabledBrightness = 1;
            }
            // Screen-space contact shadows ground hooves, posts and pebbles without a shadow-map cost.
            Best->ContactShadowLength = 0.04f;
            Best->ContactShadowLengthInWS = false;
            Best->MarkRenderStateDirty();
        }
        for (TActorIterator<ASkyLight> It(World); It && !Sky.IsValid(); ++It)
            Sky = It->GetLightComponent(), Written.SkyIntensity = -1;
        for (TActorIterator<AExponentialHeightFog> It(World); It && !Fog.IsValid(); ++It)
            Fog = It->GetComponent(), Written.FogDensity = -1;
        for (TActorIterator<ASkyAtmosphere> It(World); It && !Atmosphere.IsValid(); ++It)
        {
            Atmosphere = It->GetComponent();
            Authored.AirTint = Atmosphere->SkyLuminanceFactor;
        }
    }
    // Anything another feature wrote since our last write becomes the new authored value.
    if (auto* L = Sun.Get())
    {
        if (Written.SunIntensity < 0 || !L->GetComponentRotation().Equals(Written.SunRotation, 0.01f))
            Authored.SunRotation = L->GetComponentRotation();
        if (Written.SunIntensity < 0 || !FMath::IsNearlyEqual(L->Intensity, Written.SunIntensity, 1e-3f))
            Authored.SunIntensity = L->Intensity;
        if (Written.SunIntensity < 0 || !L->GetLightColor().Equals(Written.SunColor, 1e-3f))
            Authored.SunColor = L->GetLightColor();
    }
    if (auto* S = Sky.Get())
    {
        if (Written.SkyIntensity < 0 || !FMath::IsNearlyEqual(S->Intensity, Written.SkyIntensity, 1e-3f))
            Authored.SkyIntensity = S->Intensity;
        if (Written.SkyIntensity < 0 || !S->GetLightColor().Equals(Written.SkyColor, 1e-3f))
            Authored.SkyColor = S->GetLightColor();
    }
    if (auto* F = Fog.Get())
    {
        if (Written.FogDensity < 0 || !FMath::IsNearlyEqual(F->FogDensity, Written.FogDensity, 1e-6f))
            Authored.FogDensity = F->FogDensity;
        if (Written.FogDensity < 0 || !FMath::IsNearlyEqual(F->FogHeightFalloff, Written.FogFalloff, 1e-6f))
            Authored.FogFalloff = F->FogHeightFalloff;
        if (Written.FogDensity < 0 || !F->FogInscatteringLuminance.Equals(Written.FogColor, 1e-4f))
            Authored.FogColor = F->FogInscatteringLuminance;
        if (Written.FogDensity < 0 || !F->DirectionalInscatteringLuminance.Equals(Written.FogGlow, 1e-4f))
            Authored.FogGlow = F->DirectionalInscatteringLuminance;
    }
}

void UClimateDirector::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(DeltaTime, TickType, Tick);
    UWorld* World = GetWorld();
    const auto* State = AWeatherState::Find(World);
    const auto* Game = World->GetGameState();
    if (!State || !Game)
        return;
    if (!bCaptured)
        Capture();
    const double Time = Game->GetServerWorldTimeSeconds();
    const FWeatherCue& Cue = State->Cue;
    const Weather::FCue SkyCue = Cue.Sky();

    Showing.Air = Weather::Air(SkyCue, Time);
    const float Hour = Cue.HourAt(Time);
    const bool bSky = Inputs.bActive;
    if (bSky)
        Showing.Air.Fog = FMath::Min(1.f, Showing.Air.Fog + FMath::Max(0.f, Inputs.ExtraFog));
    const float Elevation = bSky ? Inputs.SunElevation : Hour < 0 ? 30 : float(Weather::SunAngles(Hour).X);
    Showing.Daylight = FMath::Clamp((Elevation + 4) / 10, 0.f, 1.f) * (bSky ? 1 - 0.85f * FMath::Clamp(Inputs.Dimming, 0.f, 1.f) : 1.f);
    if (Serial != Cue.Serial)
    {
        // Joined late, or the server turned the weather: rebuild the ground from the cue alone.
        Showing.Ground = Weather::Reconstruct(SkyCue, Time, Showing.Daylight);
        Serial = Cue.Serial;
    }
    else
        Weather::Step(Showing.Ground, Showing.Air, Showing.Daylight, FMath::Min(DeltaTime, 0.25f));

    // One gusting wind for every material, slowly veering. The clock advances faster in strong wind
    // so gusts travel quicker without jumping when the wind changes.
    const float Heading = bSky ? FMath::Atan2(Inputs.WindDir.Y, Inputs.WindDir.X) + 0.08f * FMath::Sin(Time * 0.05)
                               : 1.25f + 0.3f * FMath::Sin(Time * 0.05);
    const float Gust = 0.8f + 0.3f * FMath::Sin(Time * 0.21) + 0.2f * FMath::Sin(Time * 0.53 + 1.3);
    Showing.WindDir = FVector2D(FMath::Cos(Heading), FMath::Sin(Heading));
    Showing.WindStrength = Showing.Air.Wind * Gust * 1.6f;
    // Start from server time and ease back toward it while the wind holds steady, so every peer's
    // cloud shadows and gust fronts line up. A change in the wind moves the clock smoothly instead.
    const float Steady = Weather::WindClockAt(Time, Showing.Air.Wind);
    if (WindClock < 0)
        WindClock = Steady;
    WindClock = FMath::Fmod(WindClock + DeltaTime * (0.5f + 1.5f * Showing.Air.Wind), WindClockWrap);
    float Behind = Steady - WindClock;
    const float WindNow = Showing.Air.Wind;
    Behind -= WindClockWrap * FMath::RoundToFloat(Behind / WindClockWrap);
    if (FMath::Abs(Behind) < 30 && WindNow == LastWind)
        WindClock = FMath::Fmod(WindClock + Behind * FMath::Min(1.f, DeltaTime * 0.5f) + WindClockWrap, WindClockWrap);
    LastWind = WindNow;
    Showing.WindClock = WindClock;
    Showing.Flash = Weather::Lightning(Time, Showing.Air.Storm) * (Riding::ReducedMotion() ? 0.3f : 1.f) * (bSky ? Inputs.FlashScale : 1.f);
    bLive = true;

    if (Feature && Feature->Climate)
        if (auto* Params = World->GetParameterCollectionInstance(Feature->Climate))
        {
            const auto& A = Showing.Air;
            const auto& G = Showing.Ground;
            Params->SetVectorParameterValue(TEXT("Air"), FLinearColor(A.Cloud, A.Rain, A.Snow, A.Fog));
            Params->SetVectorParameterValue(TEXT("Air2"), FLinearColor(A.Mist, A.Storm, A.Cold, Showing.Flash));
            Params->SetVectorParameterValue(TEXT("Ground"), FLinearColor(G.Wet, G.Puddle, G.Snow, G.Drip));
            Params->SetVectorParameterValue(TEXT("Wind"),
                FLinearColor(Showing.WindDir.X, Showing.WindDir.Y, Showing.WindStrength, WindClock));
            const FVector Toward = Sun.IsValid() ? -Sun->GetDirection() : FVector(0, 0, 1);
            Params->SetVectorParameterValue(TEXT("Sun"), FLinearColor(Toward.X, Toward.Y, Toward.Z, Showing.Daylight));
            // y: fair-weather cloud shade the level asked for (Weather::SetFairShade).
            Params->SetVectorParameterValue(TEXT("Debug"),
                FLinearColor(float(CVarDebug.GetValueOnGameThread()), Weather::FairShade(World), 0, 0));
        }
    Adopt(DeltaTime);
    Light(Cue, Time, DeltaTime);
    Fall(DeltaTime);
}

void UClimateDirector::Light(const FWeatherCue& Cue, double Time, float Dt)
{
    const auto& A = Showing.Air;
    const float Hour = Cue.HourAt(Time);
    // Thick cloud takes most of the direct sun but leaves the edges of shadows readable.
    // Measured from fair weather (cloud 0.1), so a clear sky reproduces the authored light exactly.
    const float Veil = FMath::Pow(FMath::Clamp((A.Cloud - 0.1f) / 0.9f, 0.f, 1.f), 1.6f);
    const float Direct = FMath::Lerp(1.f, 0.07f, Veil) * (1 - 0.5f * A.Storm) * (1 - 0.35f * A.Mist);
    // The level's own colour casts go before its light does.
    const float Hush = FMath::Min(1.f, Veil * 1.5f);
    float Night = 0;
    if (auto* L = Sun.Get())
    {
        FRotator Rotation = Authored.SunRotation;
        FLinearColor Color = Authored.SunColor;
        float Intensity = Authored.SunIntensity;
        if (Hour >= 0 || Inputs.bActive)
        {
            // Keep the level's own bearing at 17:00 and swing the sun around it, unless another
            // feature supplies the physical sky.
            const bool bSky = Inputs.bActive;
            const FVector2D Angles = bSky ? FVector2D(Inputs.SunElevation, 0) : Weather::SunAngles(Hour);
            const float Offset = Authored.SunRotation.Yaw + 180 - float(Weather::SunAngles(17).Y);
            const double SunYaw = bSky ? double(Inputs.SunYaw) + 180 : Angles.Y + Offset + 180; // The light travels away from the sun.
            const float Elevation = float(Angles.X);
            Night = FMath::Clamp((-Elevation - 2) / 6, 0.f, 1.f);
            if (Night > 0)
            {
                // A low moon opposite the sun keeps silhouettes and the trail readable. A real moon
                // above the horizon lights from where it stands, brighter as it fills.
                const bool bMoon = bSky && Inputs.MoonElevation > 5;
                Rotation = bMoon ? FRotator(-FMath::Max(Inputs.MoonElevation, 8.f), Inputs.MoonYaw + 180, 0)
                         : bSky  ? FRotator(-38, Inputs.SunYaw, 0)
                                 : FRotator(-38, Angles.Y + Offset, 0);
                Color = Moon;
                Intensity = Authored.SunIntensity * 0.045f * Night * (bSky ? 0.35f + 0.65f * FMath::Clamp(Inputs.MoonLight, 0.f, 1.f) : 1.f);
            }
            else
            {
                Rotation = FRotator(-FMath::Max(Elevation, 1.f), SunYaw, 0);
                // Low sun is warm, high sun is white. Fade through the horizon.
                const float Low = FMath::Clamp(1 - Elevation / 35, 0.f, 1.f);
                Color = Mix(FLinearColor(1.f, 0.96f, 0.9f), FLinearColor(1.f, 0.62f, 0.36f), Low * Low);
                Intensity *= FMath::Clamp((Elevation + 2) / 6, 0.f, 1.f) * (bSky ? 1 - FMath::Clamp(Inputs.Dimming, 0.f, 1.f) : 1.f);
            }
        }
        L->SetWorldRotation(Rotation);
        L->SetIntensity(Intensity * Direct);
        L->SetLightColor(Mix(Color, Overcast, Veil * 0.85f));
        L->BloomScale = Authored.BloomScale * (1 - Veil);
        Written.SunRotation = L->GetComponentRotation();
        Written.SunIntensity = L->Intensity;
        Written.SunColor = L->GetLightColor();
    }
    // Open sky fills the shade: cooler and brighter under cloud, a flash lights everything at once.
    if (auto* S = Sky.Get())
    {
        const float Day = Hour < 0 && !Inputs.bActive ? 1 : FMath::Lerp(0.18f, 1.f, Showing.Daylight);
        S->SetIntensity(Authored.SkyIntensity * Day * (1 + 0.55f * Veil - 0.25f * A.Storm) * (1 + 3.5f * Showing.Flash));
        S->SetLightColor(Mix(Mix(Authored.SkyColor, FLinearColor(0.86f, 0.9f, 1.f), Veil), Moon, Night * 0.6f));
        Written.SkyIntensity = S->Intensity;
        Written.SkyColor = S->GetLightColor();
    }
    if (auto* F = Fog.Get())
    {
        // Haze for distance, mist for low ground. Rain greys the distance and shortens the view.
        float Thicken = 1 + 5 * A.Fog + 3 * A.Mist + 2.5f * A.Rain + 4 * A.Snow;
        if (Inputs.bActive && Inputs.FogLimit > 0)
            Thicken = FMath::Min(Thicken, Inputs.FogLimit); // Keep the immediate route visible.
        F->SetFogDensity(Authored.FogDensity * Thicken);
        F->SetFogHeightFalloff(Authored.FogFalloff * (1 + 1.5f * A.Mist));
        FLinearColor Grey = Mix(Authored.FogColor, FLinearColor(0.42f, 0.47f, 0.55f), Veil * 0.8f);
        if (Inputs.bActive && Inputs.FogTintAmount > 0)
            Grey = Mix(Grey, Inputs.FogTint * Grey.GetLuminance() * 1.4f, Inputs.FogTintAmount);
        F->SetFogInscatteringColor(Mix(Grey, FLinearColor(0.07f, 0.09f, 0.16f), Night) * (1 + 2.5f * Showing.Flash));
        Written.FogDensity = F->FogDensity;
        Written.FogFalloff = F->FogHeightFalloff;
        // Cloud hides the sun, so its warm glow leaves the haze.
        F->SetDirectionalInscatteringColor(Authored.FogGlow * (1 - Hush));
        Written.FogColor = F->FogInscatteringLuminance;
        Written.FogGlow = F->DirectionalInscatteringLuminance;
    }
    // A level's tinted blue sky greys over, which keeps snow and wet ground from turning violet.
    if (auto* Air = Atmosphere.Get())
    {
        const float Grey = Authored.AirTint.GetLuminance();
        Air->SetSkyLuminanceFactor(Mix(Authored.AirTint, FLinearColor(Grey, Grey, Grey), Hush));
    }
    if (Grade)
    {
        FPostProcessSettings P;
        const FPostProcessSettings& B = Authored.Post;
        auto Scale = [](const FVector4& V, float S) { return FVector4(V.X * S, V.Y * S, V.Z * S, V.W); };
        const FVector4 Sat = Authored.bPost && B.bOverride_ColorSaturation ? B.ColorSaturation : FVector4(1, 1, 1, 1);
        P.bOverride_ColorSaturation = true;
        P.ColorSaturation = Scale(Sat, 1 - 0.22f * Veil - 0.12f * Night);
        P.bOverride_AutoExposureBias = true;
        // Let the storm darken the valley, but never crush the shade.
        P.AutoExposureBias = (Authored.bPost && B.bOverride_AutoExposureBias ? B.AutoExposureBias : 0) - 0.85f * Veil - 0.35f * A.Storm - 1.5f * Night
            + 0.7f * A.Snow * (1 - Night); // Fresh snow bounces what light there is.
        // A low warm sun and a blue sky add up to violet on white ground. Pull snowfall back to a clean, cool white.
        const float Powder = FMath::Min(1.f, A.Snow * 1.6f) * (1 - Night);
        const FVector4 Gain = Authored.bPost && B.bOverride_ColorGain ? B.ColorGain : FVector4(1, 1, 1, 1);
        P.bOverride_ColorGain = true;
        P.ColorGain = FVector4(Gain.X * (1 - 0.06f * Powder), Gain.Y * (1 + 0.12f * Powder), Gain.Z * (1 - 0.06f * Powder), Gain.W);
        P.bOverride_WhiteTemp = true;
        P.WhiteTemp = (Authored.bPost && B.bOverride_WhiteTemp ? B.WhiteTemp : 6500) + 700 * Veil + 900 * Night;
        P.bOverride_BloomIntensity = true;
        P.BloomIntensity = (Authored.bPost && B.bOverride_BloomIntensity ? B.BloomIntensity : 0.675f) * (1 - 0.6f * Veil);
        Grade->Settings = P;
        // Fair weather at the level's own hour leaves the authored grade alone.
        Grade->BlendWeight = FMath::Clamp(Veil * 3 + Night + A.Storm + A.Mist, 0.f, 1.f);
    }
}

void UClimateDirector::Fall(float Dt)
{
    const auto* PC = GetWorld()->GetFirstPlayerController();
    if (!PC || !PC->PlayerCameraManager)
        return;
    const FVector Eye = PC->PlayerCameraManager->GetCameraLocation();
    if (Dome)
    {
        const bool bShow = Showing.Air.Cloud > 0.4f;
        if (Dome->IsVisible() != bShow)
            Dome->SetVisibility(bShow);
        if (bShow)
            Dome->SetWorldLocation(FVector(Eye.X, Eye.Y, Eye.Z - 1500));
    }
    // The material wraps each streak into a lattice around the eye; the mesh only has to stay in view.
    for (auto [Mesh, Amount] : {TPair<UStaticMeshComponent*, float>{Rain, Showing.Air.Rain}, {Snow, Showing.Air.Snow}})
        if (Mesh)
        {
            const bool bShow = Amount > 0.01f;
            if (Mesh->IsVisible() != bShow)
                Mesh->SetVisibility(bShow);
            if (bShow)
                Mesh->SetWorldLocation(Eye);
        }
}
