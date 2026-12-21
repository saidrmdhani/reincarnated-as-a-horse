#include "Features/Weather/ClimateDirector.h"
#include "Features/Weather/HorseWeathering.h"
#include "Features/Weather/WeatherModel.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWeatherOrder, "HorseGame.Weather.StormArrivesInOrder",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FWeatherOrder::RunTest(const FString&)
{
    using namespace Weather;
    const FCue In{EPreset::Clear, EPreset::Storm, 100, 60};
    const FAir Early = Air(In, 100 + 20);
    TestTrue(TEXT("Cloud and wind arrive before the first drop"), Early.Cloud > 0.4f && Early.Wind > 0.2f && Early.Rain < 0.05f);
    TestEqual(TEXT("Fully arrived"), Air(In, 200).Rain, 1.f);
    const FCue Out{EPreset::Storm, EPreset::After, 0, 60};
    const FAir Clearing = Air(Out, 30);
    TestTrue(TEXT("Rain stops before the cloud breaks"), Clearing.Rain < 0.1f && Clearing.Cloud > 0.8f);
    EPreset Parsed;
    for (int32 I = 0; I < int32(EPreset::Count); ++I)
        TestTrue(TEXT("Names round trip"), Parse(Name(EPreset(I)), Parsed) && Parsed == EPreset(I));
    TestFalse(TEXT("Unknown name"), Parse(TEXT("Frogs"), Parsed));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWeatherGround, "HorseGame.Weather.GroundWetsAndDries",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FWeatherGround::RunTest(const FString&)
{
    using namespace Weather;
    const FCue Rain{EPreset::Clear, EPreset::Rain, 0, 30};
    const FGround Soon = Reconstruct(Rain, 40), Later = Reconstruct(Rain, 240);
    TestTrue(TEXT("Surfaces darken before puddles form"), Soon.Wet > 0.1f && Soon.Puddle < 0.05f);
    TestTrue(TEXT("Puddles collect in steady rain"), Later.Puddle > 0.3f && Later.Wet > 0.9f);
    TestTrue(TEXT("Every peer rebuilds the same ground"), Reconstruct(Rain, 240).Puddle == Later.Puddle);

    const FCue Clearing{EPreset::Rain, EPreset::Clear, 0, 30};
    const FGround Wet = Reconstruct(Clearing, 45), Dry = Reconstruct(Clearing, 900);
    TestTrue(TEXT("Wet surfaces remain after the rain stops"), Wet.Wet > 0.7f && Wet.Drip > 0.3f);
    TestTrue(TEXT("Sunlight dries the landscape"), Dry.Wet < 0.15f && Dry.Puddle < Wet.Puddle);

    const FCue Thaw{EPreset::Snow, EPreset::Clear, 0, 30};
    const FGround Slush = Reconstruct(Thaw, 120);
    TestTrue(TEXT("Thaw leaves patchy snow and wet ground"), Slush.Snow < 1 && Slush.Snow > 0.2f && Slush.Wet > 0.2f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWeatherSky, "HorseGame.Weather.SunAndLightning",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FWeatherSky::RunTest(const FString&)
{
    using namespace Weather;
    TestTrue(TEXT("Noon is high"), SunAngles(12.75f).X > 50);
    TestTrue(TEXT("Midnight is dark"), SunAngles(0).X < 0);
    TestTrue(TEXT("Golden hour is low"), SunAngles(18).X > 0 && SunAngles(18).X < 20);
    int32 Lit = 0, Rapid = 0;
    float Last = 0;
    for (int32 I = 0; I < 36000; ++I)
    {
        const float Flash = Lightning(I * 0.05, 1);
        Lit += Flash > 0.05f;
        TestEqual(TEXT("No lightning without a storm"), Lightning(I * 0.05, 0), 0.f);
        Rapid += Flash > 0.5f && Last < 0.05f;
        Last = Flash;
    }
    TestTrue(TEXT("Flashes are rare"), Lit < 36000 / 20);
    TestTrue(TEXT("Some strikes in half an hour of storm"), Rapid > 20 && Rapid < 400);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWeatherCoat, "HorseGame.Weather.CoatTellsTheStory",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FWeatherCoat::RunTest(const FString&)
{
    using namespace Weather;
    auto Ride = [](FCoat Coat, const FExposure& E, float Seconds) {
        for (float T = 0; T < Seconds; T += 0.1f)
            Wear(Coat, E, 0.1f);
        return Coat;
    };
    FExposure Stream;
    Stream.Surface = ESurface::Water;
    Stream.Immersion = 1;
    Stream.Speed = 150;
    const FCoat Waded = Ride({}, Stream, 2);
    TestTrue(TEXT("Wading soaks the legs first"), Waded.LegWet > 0.9f && Waded.BodyWet < 0.05f);

    FExposure Gallop;
    Gallop.Surface = ESurface::Trail;
    Gallop.Speed = 900;
    Gallop.Ground.Wet = 1;
    Gallop.Air = Target(EPreset::Overcast);
    const FCoat Muddy = Ride({}, Gallop, 20);
    TestTrue(TEXT("Mud builds at a gallop on a wet trail"), Muddy.Mud > 0.5f);
    TestTrue(TEXT("The stream washes mud off"), Ride(Muddy, Stream, 10).Mud < 0.15f);

    FExposure Sun;
    Sun.Air = Target(EPreset::Clear);
    const FCoat Dried = Ride(Waded, Sun, 240);
    TestTrue(TEXT("Legs dry in the sun"), Dried.LegWet < 0.2f);

    FExposure Blizzard;
    Blizzard.Air = Target(EPreset::Blizzard);
    const FCoat Snowy = Ride({}, Blizzard, 60);
    TestTrue(TEXT("Snow settles on a standing horse"), Snowy.Snow > 0.6f);
    Blizzard.Speed = 900;
    TestTrue(TEXT("A gallop shakes it loose"), Ride(Snowy, Blizzard, 30).Snow < Snowy.Snow * 0.6f);
    FExposure Dusty;
    Dusty.Surface = ESurface::Trail;
    Dusty.Speed = 900;
    TestTrue(TEXT("A dry trail raises dust on the legs"), Ride({}, Dusty, 30).Dust > 0.2f);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWeatherWindClock, "HorseGame.Weather.WindClockFollowsServerTime",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FWeatherWindClock::RunTest(const FString&)
{
    // Two peers joining at different moments agree on where the cloud shadows are.
    TestEqual(TEXT("Same server time, same clock"), Weather::WindClockAt(812.5, 0.35f), Weather::WindClockAt(812.5, 0.35f));
    TestTrue(TEXT("Stronger wind runs faster"), Weather::WindClockAt(100, 1) > Weather::WindClockAt(100, 0.35f));
    const float Clock = Weather::WindClockAt(1e7, 0.35f);
    TestTrue(TEXT("Wraps within the material's range"), Clock >= 0 && Clock < 3600);
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "Features/Weather/RideAudio.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRideSoundTest, "HorseGame.Weather.RideAudio",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FRideSoundTest::RunTest(const FString&)
{
    Weather::FRideAudio Ride;
    int32 Snorts = 0;
    auto Run = [&](float Speed, int32 Steps)
    {
        for (int32 I = 0; I < Steps; ++I)
            Snorts += Ride.Step(Speed, .05f);
    };
    Run(153, 100);
    TestTrue(TEXT("Calm daytime walk"), Ride.CanSing(1, 0, 0) && Ride.Rush < .01f);
    TestFalse(TEXT("No night calls"), Ride.CanSing(0, 0, 0));
    TestFalse(TEXT("No storm calls"), Ride.CanSing(1, 1, 0));
    Run(772, 120);
    TestTrue(TEXT("Wind takes over at gallop"), Ride.Rush > .95f && !Ride.CanSing(1, 0, 0));
    TestEqual(TEXT("No snort during exertion"), Snorts, 0);
    Run(0, 240);
    TestEqual(TEXT("One recovery snort"), Snorts, 1);
    TestTrue(TEXT("Settles at rest"), Ride.Rush < .01f && Ride.Effort < .01f);
    return true;
}
#endif
