#include "Features/Weather/WeatherModel.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
using namespace Weather;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWeatherOrder, "HorseGame.Weather.StormArrivesInOrder",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FWeatherOrder::RunTest(const FString&)
{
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
#endif
