#include "Features/Weather/WeatherState.h"
#include "Features/Weather/ClimateDirector.h"
#include "Features/Weather/Gust.h"
#include "Features/Weather/HorseWeathering.h"
#include "Features/Weather/Soundscape.h"
#include "Sound/SoundBase.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
double ServerTime(const UWorld* World)
{
    const auto* State = World ? World->GetGameState() : nullptr;
    return State ? State->GetServerWorldTimeSeconds() : World ? World->GetTimeSeconds() : 0;
}

// A believable afternoon: build up, rain, pass, dry. Durations in seconds.
struct FTurn
{
    Weather::EPreset Preset;
    float Blend, Hold;
};
constexpr FTurn Cycle[] = {
    {Weather::EPreset::Cloudy, 40, 50},   {Weather::EPreset::Overcast, 35, 25}, {Weather::EPreset::Drizzle, 25, 20},
    {Weather::EPreset::Rain, 25, 45},     {Weather::EPreset::Storm, 20, 35},    {Weather::EPreset::Rain, 20, 25},
    {Weather::EPreset::After, 50, 90},    {Weather::EPreset::Clear, 60, 120},   {Weather::EPreset::Mist, 50, 60},
    {Weather::EPreset::Clear, 50, 90},
};

void Apply(UWorld* World, const TArray<FString>& Args, bool bHour)
{
    if (!World || Args.IsEmpty())
        return;
    float A = 0, B = bHour ? 0 : 20;
    Weather::EPreset Preset = Weather::EPreset::Clear;
    if (bHour)
        A = FCString::Atof(*Args[0]);
    else if (!Weather::Parse(Args[0], Preset))
    {
        UE_LOG(LogTemp, Warning, TEXT("Weather: unknown preset %s"), *Args[0]);
        return;
    }
    if (Args.Num() > 1)
        B = FCString::Atof(*Args[1]);
    if (World->GetNetMode() != NM_Client)
    {
        if (auto* State = AWeatherState::Find(World))
            bHour ? State->SetHour(A, B) : State->SetPreset(Preset, B);
        return;
    }
    const auto* PC = World->GetFirstPlayerController();
    auto* Remote = PC && PC->GetPawn() ? PC->GetPawn()->FindComponentByClass<UWeatherRemote>() : nullptr;
    if (!Remote)
        return;
    bHour ? Remote->ServerSetHour(A, B) : Remote->ServerSetWeather(uint8(Preset), B);
}

FAutoConsoleCommandWithWorldAndArgs WeatherCommand(TEXT("horse.Weather"),
    TEXT("horse.Weather <Clear|Cloudy|Overcast|Drizzle|Rain|Storm|Mist|After|Snow|Blizzard> [BlendSeconds]"),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) { Apply(World, Args, false); }));
FAutoConsoleCommandWithWorldAndArgs HourCommand(TEXT("horse.Hour"),
    TEXT("horse.Hour <Hour 0-24, negative for the level's own sun> [SecondsPerDay]"),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) { Apply(World, Args, true); }));
} // namespace

float FWeatherCue::HourAt(double Time) const
{
    if (Hour < 0)
        return -1;
    return DayLength > 0 ? FMath::Fmod(Hour + float((Time - HourStart) / DayLength) * 24.f, 24.f) : Hour;
}

AWeatherState::AWeatherState()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    SetNetUpdateFrequency(1);
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickInterval = 1;
}

void AWeatherState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AWeatherState, Cue);
}

AWeatherState* AWeatherState::Find(const UWorld* World)
{
    if (!World)
        return nullptr;
    TActorIterator<AWeatherState> It(const_cast<UWorld*>(World));
    return It ? *It : nullptr;
}

void AWeatherState::SetPreset(Weather::EPreset Preset, float Blend)
{
    const double Now = ServerTime(GetWorld());
    // Start the turn from whatever is showing now, so a change mid-transition never snaps.
    const Weather::FAir Showing = Weather::Air(Cue.Sky(), Now);
    const Weather::FAir From = Weather::Target(Weather::EPreset(Cue.From));
    const Weather::FAir To = Weather::Target(Weather::EPreset(Cue.To));
    float Progress = 0, Spread = 0;
    for (int32 C = 0; C < Weather::FAir::Num; ++C)
        if (FMath::Abs(To[C] - From[C]) > 1e-3f)
        {
            Progress += (Showing[C] - From[C]) / (To[C] - From[C]);
            Spread += 1;
        }
    Cue.From = (Spread > 0 && Progress / Spread > 0.5f) ? Cue.To : Cue.From;
    Cue.To = uint8(Preset);
    Cue.Start = Now;
    Cue.Blend = FMath::Max(0.f, Blend);
    ++Cue.Serial;
    ForceNetUpdate();
    UE_LOG(LogTemp, Display, TEXT("Weather: %s -> %s over %.0f s"), Weather::Name(Weather::EPreset(Cue.From)), Weather::Name(Preset), Blend);
}

void AWeatherState::SetHour(float Hour, float DayLength)
{
    Cue.Hour = Hour;
    Cue.DayLength = FMath::Max(0.f, DayLength);
    Cue.HourStart = ServerTime(GetWorld());
    ++Cue.Serial;
    ForceNetUpdate();
}

void AWeatherState::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!HasAuthority() || !bCycle)
        return;
    const double Now = ServerTime(GetWorld());
    if (Now < NextTurn)
        return;
    const FTurn& Turn = Cycle[CycleStep++ % UE_ARRAY_COUNT(Cycle)];
    SetPreset(Turn.Preset, Turn.Blend);
    NextTurn = Now + Turn.Blend + Turn.Hold;
}

void UWeatherRemote::ServerSetWeather_Implementation(uint8 Preset, float Blend)
{
    if (auto* State = AWeatherState::Find(GetWorld()); State && Preset < uint8(Weather::EPreset::Count))
        State->SetPreset(Weather::EPreset(Preset), FMath::Clamp(Blend, 0.f, 600.f));
}

void UWeatherRemote::ServerSetHour_Implementation(float Hour, float DayLength)
{
    if (auto* State = AWeatherState::Find(GetWorld()))
        State->SetHour(FMath::Clamp(Hour, -1.f, 24.f), FMath::Clamp(DayLength, 0.f, 86400.f));
}

UWeatherFeature::UWeatherFeature()
{
    bEnabledByDefault = true;
    static ConstructorHelpers::FObjectFinder<UMaterialParameterCollection> Collection(TEXT("/Game/Features/Weather/Climate.Climate"));
    Climate = Collection.Object;
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Shade(TEXT("/Game/Features/Weather/CloudShade.CloudShade"));
    CloudShade = Shade.Object;
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Streaks(TEXT("/Game/Features/Weather/Precipitation.Precipitation"));
    Precipitation = Streaks.Object;
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Rain(TEXT("/Game/Features/Weather/RainFall.RainFall"));
    RainMaterial = Rain.Object;
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Snow(TEXT("/Game/Features/Weather/SnowFall.SnowFall"));
    SnowMaterial = Snow.Object;
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Dome(TEXT("/Game/Features/Weather/Overcast.Overcast"));
    Overcast = Dome.Object;
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Print(TEXT("/Game/Features/Weather/Hoofprint.Hoofprint"));
    Hoofprint = Print.Object;
    TArray<FString> Names;
    for (const TCHAR* Surface : {TEXT("Grass"), TEXT("Trail"), TEXT("Wood"), TEXT("Stone"), TEXT("Water"), TEXT("Snow")})
        for (int32 Take = 0; Take < 3; ++Take)
            Names.Add(FString::Printf(TEXT("Hoof_%s_%d"), Surface, Take));
    Names.Append({TEXT("Wind"), TEXT("Rain"), TEXT("Thunder"), TEXT("Creek"), TEXT("Rush"),
                  TEXT("Bird0"), TEXT("Bird1"), TEXT("Bird2"), TEXT("Blow0"), TEXT("Blow1"), TEXT("Recover")});
    for (const FString& Name : Names)
    {
        ConstructorHelpers::FObjectFinder<USoundBase> Sound(*FString::Printf(TEXT("/Game/Features/Weather/Sounds/%s.%s"), *Name, *Name));
        Sounds.Add(Sound.Object);
    }
}

void UWeatherFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() != NM_Client)
    {
        FActorSpawnParameters Params;
        Params.Name = TEXT("Weather");
        auto* State = World.SpawnActor<AWeatherState>(AWeatherState::StaticClass(), FTransform::Identity, Params);
        const TCHAR* Line = FCommandLine::Get();
        FString Text;
        Weather::EPreset Preset = Weather::EPreset::Clear;
        if (FParse::Value(Line, TEXT("Weather="), Text) && Weather::Parse(Text, Preset))
        {
            // Start already settled in the requested weather, unless a blend was asked for.
            float Blend = 0;
            FParse::Value(Line, TEXT("WeatherBlend="), Blend);
            if (Blend > 0)
                State->SetPreset(Preset, Blend);
            else
            {
                State->Cue.From = State->Cue.To = uint8(Preset);
                ++State->Cue.Serial;
            }
        }
        float Hour = -1, DayLength = 0;
        if (FParse::Value(Line, TEXT("Hour="), Hour))
        {
            FParse::Value(Line, TEXT("DayLength="), DayLength);
            State->SetHour(Hour, DayLength);
        }
        State->bCycle = FParse::Param(Line, TEXT("WeatherCycle"));
    }
    if (World.GetNetMode() == NM_DedicatedServer || !FApp::CanEverRender())
        return;
    auto* Director = NewObject<UClimateDirector>(World.GetWorldSettings(), TEXT("ClimateDirector"));
    Director->Feature = this;
    Director->RegisterComponent();
    auto* Wear = NewObject<UHorseWeathering>(World.GetWorldSettings(), TEXT("HorseWeathering"));
    Wear->PrintMesh = Hoofprint;
    Wear->RegisterComponent();
    auto* Scape = NewObject<USoundscape>(World.GetWorldSettings(), TEXT("Soundscape"));
    if (Sounds.Num() == 29)
    {
        Scape->Hooves = TArray<TObjectPtr<USoundBase>>(Sounds.GetData(), 18);
        Scape->Wind = Sounds[18];
        Scape->Rain = Sounds[19];
        Scape->Thunder = Sounds[20];
        Scape->Creek = Sounds[21];
        Scape->RushSound = Sounds[22];
        Scape->Birds.Append(Sounds.GetData() + 23, 3);
        Scape->Breaths.Append(Sounds.GetData() + 26, 2);
        Scape->Recovery = Sounds[28];
    }
    Scape->RegisterComponent();
}

void UWeatherFeature::HorseReady(AHorseRunner& Horse)
{
    AddReplicatedComponent<UWeatherRemote>(Horse);
}

namespace Weather
{
bool Now(const UWorld* World, FNow& Out)
{
    if (!World)
        return false;
    if (const auto* Settings = World->GetWorldSettings())
        if (const auto* Director = Settings->FindComponentByClass<UClimateDirector>(); Director && Director->bLive)
        {
            Out = Director->Showing;
            return true;
        }
    const auto* State = AWeatherState::Find(World);
    if (!State)
        return false;
    const double Time = ServerTime(World);
    Out.Air = Air(State->Cue.Sky(), Time);
    Out.Ground = Settled(EPreset(State->Cue.To));
    Out.WindStrength = Out.Air.Wind;
    Out.WindClock = WindClockAt(Time, Out.Air.Wind);
    return true;
}

FVector WindAt(const FNow& Now, const FVector& Place)
{
    return FVector(Now.WindDir, 0) * gust::speed({Now.WindDir.X, Now.WindDir.Y, Now.WindStrength, Now.WindClock}, Place.X, Place.Y);
}

void SetSkyInputs(const UWorld* World, const FSkyInputs& Inputs)
{
    if (const auto* Settings = World ? World->GetWorldSettings() : nullptr)
        if (auto* Director = Settings->FindComponentByClass<UClimateDirector>())
            Director->Inputs = Inputs;
}
} // namespace Weather
