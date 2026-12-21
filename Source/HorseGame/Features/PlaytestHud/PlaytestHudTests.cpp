#include "Features/PlaytestHud/PlaytestHud.h"
#include "Features/PlaytestHud/PlaytestReadings.h"
#include "Misc/AutomationTest.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlaytestFrameMeterTest, "HorseGame.PlaytestHud.FrameMeter",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPlaytestFrameMeterTest::RunTest(const FString&)
{
    using namespace PlaytestHud;
    FFrameMeter Meter;
    TestFalse(TEXT("the first sample only starts the window"), Meter.Sample(1000, 10.0));
    TestFalse(TEXT("no reading yet"), Meter.bValid);
    TestFalse(TEXT("half a window is too soon"), Meter.Sample(1012, 10.25));
    TestTrue(TEXT("a full window publishes"), Meter.Sample(1030, 10.5));
    TestEqual(TEXT("30 frames in half a second"), Meter.Fps, 60.f, .01f);
    TestEqual(TEXT("frame time"), Meter.FrameMs, 1000.f / 60.f, .01f);
    // A one-second hitch with a single frame reads as about 1 FPS, not the last fast frame.
    TestTrue(TEXT("hitch"), Meter.Sample(1031, 11.5));
    TestEqual(TEXT("hitch rate"), Meter.Fps, 1.f, .01f);
    TestEqual(TEXT("hitch frame time"), Meter.FrameMs, 1000.f, .1f);
    TestTrue(TEXT("a stalled window"), Meter.Sample(1031, 12.0));
    TestFalse(TEXT("no frames is no reading"), Meter.bValid);
    // A counter or clock that goes backwards starts over instead of publishing nonsense.
    TestFalse(TEXT("counter reset"), Meter.Sample(5, 12.6));
    TestTrue(TEXT("after the reset"), Meter.Sample(5 + 72, 13.2));
    TestEqual(TEXT("120 FPS"), Meter.Fps, 120.f, .01f);
    Meter.Reset();
    TestFalse(TEXT("reset clears the reading"), Meter.bValid);
    TestEqual(TEXT("reset text"), FpsValue(Meter), FString(TEXT("...")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlaytestPingTest, "HorseGame.PlaytestHud.Ping",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPlaytestPingTest::RunTest(const FString&)
{
    using namespace PlaytestHud;
    TestTrue(TEXT("standalone"), ReadPing(ERole::Offline, ELink::None, 40, .04f).State == EPing::Offline);
    TestTrue(TEXT("a host has no remote server"), ReadPing(ERole::Host, ELink::None, 40, .04f).State == EPing::Host);
    TestTrue(TEXT("connecting"), ReadPing(ERole::Client, ELink::Connecting, 40, .04f).State == EPing::Waiting);
    // A closed or missing connection hides the old number, even if the player state still holds one.
    TestTrue(TEXT("closed"), ReadPing(ERole::Client, ELink::Closed, 40, .04f).State == EPing::Lost);
    TestTrue(TEXT("gone"), ReadPing(ERole::Client, ELink::None, 40, .04f).State == EPing::Lost);
    const FPing Live = ReadPing(ERole::Client, ELink::Open, 34.4f, .2f);
    TestTrue(TEXT("player state first"), Live.State == EPing::Live && FMath::IsNearlyEqual(Live.Ms, 34.4f));
    const FPing Lag = ReadPing(ERole::Client, ELink::Open, 0, .012f);
    TestTrue(TEXT("connection lag before the first average"), Lag.State == EPing::Live && FMath::IsNearlyEqual(Lag.Ms, 12.f));
    TestTrue(TEXT("no sample yet"), ReadPing(ERole::Client, ELink::Open, 0, 0).State == EPing::Waiting);
    TestEqual(TEXT("rounded"), PingValue(Live), FString(TEXT("34 MS")));
    TestEqual(TEXT("loopback"), PingValue({EPing::Live, .3f}), FString(TEXT("<1 MS")));
    TestEqual(TEXT("host"), PingValue({EPing::Host, 0}), FString(TEXT("HOST")));
    TestEqual(TEXT("lost"), PingValue({EPing::Lost, 0}), FString(TEXT("LOST")));
    TestFalse(TEXT("lost is unavailable"), PingAvailable({EPing::Lost, 120}));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlaytestWordingTest, "HorseGame.PlaytestHud.Wording",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPlaytestWordingTest::RunTest(const FString&)
{
    using namespace PlaytestHud;
    TestEqual(TEXT("clock"), ClockValue(65.9), FString(TEXT("1:05")));
    TestEqual(TEXT("long clock"), ClockValue(3723), FString(TEXT("1:02:03")));
    TestEqual(TEXT("negative clock"), ClockValue(-4), FString(TEXT("0:00")));
    TestEqual(TEXT("gallop speed"), SpeedValue(772), FString(TEXT("7.7 M/S  (28 KM/H)")));
    TestEqual(TEXT("position"), PositionValue(FVector(-1800, 320, 92)), FString(TEXT("-18.0  3.2  0.9 M")));
    TestEqual(TEXT("client"), LinkValue(ERole::Client, ELink::Open), FString(TEXT("CONNECTED")));
    TestEqual(TEXT("dropped"), LinkValue(ERole::Client, ELink::Closed), FString(TEXT("DISCONNECTED")));
    TestEqual(TEXT("host"), LinkValue(ERole::Host, ELink::None), FString(TEXT("HOSTING")));
    TestEqual(TEXT("role"), RoleValue(ERole::Host), FString(TEXT("HOST (LISTEN SERVER)")));

    // Ten units a character, lines of at most 130.
    auto Measure = [](const FString& S) { return float(S.Len() * 10); };
    const TArray<FString> Lines = Wrap({TEXT("Alpha"), TEXT("Beta"), TEXT("Gamma"), TEXT("VeryLongFeatureName")}, TEXT(", "), 130, Measure);
    TestEqual(TEXT("line count"), Lines.Num(), 3);
    if (Lines.Num() == 3)
    {
        TestEqual(TEXT("first line"), Lines[0], FString(TEXT("Alpha, Beta,")));
        TestEqual(TEXT("second line"), Lines[1], FString(TEXT("Gamma,")));
        TestEqual(TEXT("an overlong word stands alone"), Lines[2], FString(TEXT("VeryLongFeatureName")));
    }

    FSnapshot Snap;
    FSection& Net = Snap.Sections.AddDefaulted_GetRef();
    Net.Title = Names::Network;
    Net.Rows.Add({TEXT("PING"), TEXT("34 MS")});
    TestNotNull(TEXT("find"), Snap.Find(Names::Network, TEXT("PING")));
    TestNull(TEXT("wrong section"), Snap.Find(Names::Character, TEXT("PING")));
    return true;
}

// The menu reads generator seeds by class path and property name. A rename elsewhere must fail here
// rather than leave the row quietly unavailable.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlaytestSeedSourcesTest, "HorseGame.PlaytestHud.SeedSources",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPlaytestSeedSourcesTest::RunTest(const FString&)
{
    using namespace PlaytestHud;
    TestTrue(TEXT("sources listed"), SeedSources().Num() > 0);
    for (const FSeedSource& Source : SeedSources())
    {
        const UClass* Class = FindObject<UClass>(nullptr, Source.Class);
        if (!TestNotNull(Source.Class, Class))
            continue;
        TestNotNull(FString::Printf(TEXT("%s has a numeric Seed"), Source.Class),
                    FindFProperty<FNumericProperty>(Class, TEXT("Seed")));
        double Seed = -1;
        TestTrue(FString::Printf(TEXT("%s default seed reads"), Source.Class),
                 PlaytestReadNumber(Class->GetDefaultObject(), TEXT("Seed"), Seed) && Seed >= 0);
    }
    double Ignored = 0;
    TestFalse(TEXT("a missing property"), PlaytestReadNumber(UObject::StaticClass()->GetDefaultObject(), TEXT("Health"), Ignored));
    TestFalse(TEXT("no object"), PlaytestReadNumber(nullptr, TEXT("Seed"), Ignored));
    return true;
}
#endif
