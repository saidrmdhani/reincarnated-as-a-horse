#include "Features/LocalSky/LocalSkyActor.h"
#include "Features/MeadowReview/MeadowReview.h"
#include "Features/Weather/WeatherModel.h"
#include "Misc/AutomationTest.h"
#include "Pasture.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS
// The engine build runs the same core as Tools/LocalSky/tests.cpp through the module that ships it,
// plus the pieces only the engine has: Weather's preset table, replication and the clock.

namespace
{
const planetground::Snapshot& LocalSkyTestSnapshot()
{
    static const planetground::Snapshot Snap = planetground::simulate(73, 4, 240);
    return Snap;
}
} // namespace

// Catches LocalSky's mirror of Weather's presets drifting: a wrong preset index turns rain into
// snow, and a wrong fog table breaks the route-visibility limit.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLocalSkyWeatherTable, "HorseGame.LocalSky.MatchesWeatherPresets",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FLocalSkyWeatherTable::RunTest(const FString& Parameters)
{
    TestEqual(TEXT("Preset count"), int32(localsky::Preset::Count), int32(Weather::EPreset::Count));
    for (int32 P = 0; P < int32(Weather::EPreset::Count); ++P)
    {
        TestEqual(TEXT("Preset name"), FString(UTF8_TO_TCHAR(localsky::name(localsky::Preset(P)))), FString(Weather::Name(Weather::EPreset(P))));
        const Weather::FAir A = Weather::Target(Weather::EPreset(P));
        const double* F = localsky::kPresetFog[P];
        TestTrue(FString::Printf(TEXT("Fog channels of %s"), Weather::Name(Weather::EPreset(P))),
                 FMath::IsNearlyEqual(A.Fog, float(F[0])) && FMath::IsNearlyEqual(A.Mist, float(F[1])) && FMath::IsNearlyEqual(A.Rain, float(F[2])) &&
                     FMath::IsNearlyEqual(A.Snow, float(F[3])));
    }
    return true;
}

// Catches a clock that drifts between peers or a server that accepts a step it cannot reach.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLocalSkyClockTest, "HorseGame.LocalSky.ClockAndRequests",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FLocalSkyClockTest::RunTest(const FString& Parameters)
{
    FLocalSkyClock C;
    C.Step = 300, C.Fraction = 0.75f, C.Start = 100, C.StepSeconds = 150;
    int32 Step;
    double Fraction;
    C.At(100 + 75, Step, Fraction);
    TestTrue(TEXT("Half a step later rolls over"), Step == 301 && FMath::IsNearlyEqual(Fraction, 0.25, 1e-9));
    C.At(50, Step, Fraction);
    TestTrue(TEXT("Before the start holds"), Step == 300 && FMath::IsNearlyEqual(Fraction, 0.75, 1e-6));
    C.StepSeconds = 0;
    C.At(1e6, Step, Fraction);
    TestTrue(TEXT("A held clock never moves"), Step == 300 && FMath::IsNearlyEqual(Fraction, 0.75, 1e-6));

    TestTrue(TEXT("The snapshot step is valid"), LocalSkyArt::ValidClock(240, 240, 0));
    TestFalse(TEXT("Before the snapshot"), LocalSkyArt::ValidClock(240, 239, 0.5f));
    TestFalse(TEXT("Too far ahead"), LocalSkyArt::ValidClock(240, 240 + LocalSkyArt::kMaxAhead + 1, 0));
    TestFalse(TEXT("Fraction of one"), LocalSkyArt::ValidClock(240, 250, 1.f));
    TestFalse(TEXT("Negative fraction"), LocalSkyArt::ValidClock(240, 250, -0.1f));
    TestFalse(TEXT("NaN fraction"), LocalSkyArt::ValidClock(240, 250, std::numeric_limits<float>::quiet_NaN()));

    const LocalSkyArt::FRequest R =
        LocalSkyArt::FromCommandLine(TEXT("-PlanetSeed=74 -PlanetStep=10 -PlanetAnchor=2,0.5,-0.25 -LocalSkyStart=rain -LocalSkyStepSeconds=0 -LocalSkyReview"));
    TestTrue(TEXT("Request parsed"), R.Seed == 74 && R.Step == 61 && R.bHasAnchor && R.Anchor.face == 2 && R.Anchor.u == 0.5 && R.Start == TEXT("rain") &&
                                         R.StepSeconds == 0 && R.bReview);
    return true;
}

// Catches shared state that is not replicated, or snapshot inputs that replicate every frame.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLocalSkyReplication, "HorseGame.LocalSky.Replication",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FLocalSkyReplication::RunTest(const FString& Parameters)
{
    ALocalSkyState::StaticClass()->SetUpRuntimeReplicationData();
    TArray<FLifetimeProperty> Props;
    GetDefault<ALocalSkyState>()->GetLifetimeReplicatedProps(Props);
    auto Find = [&](const TCHAR* Name) -> const FLifetimeProperty* {
        const FProperty* Prop = ALocalSkyState::StaticClass()->FindPropertyByName(Name);
        if (!Prop)
            return nullptr;
        for (const FLifetimeProperty& L : Props)
            if (L.RepIndex == Prop->RepIndex)
                return &L;
        return nullptr;
    };
    for (const TCHAR* Name : {TEXT("Clock"), TEXT("ClockDigest"), TEXT("HistoryDigest"), TEXT("DigestSerial"), TEXT("Refusals")})
    {
        const FLifetimeProperty* L = Find(Name);
        TestTrue(FString::Printf(TEXT("%s replicates on change"), Name), L && L->Condition == COND_None);
    }
    for (const TCHAR* Name : {TEXT("Seed"), TEXT("Depth"), TEXT("BaseStep"), TEXT("Face"), TEXT("U"), TEXT("V"), TEXT("WorldDigest")})
    {
        const FLifetimeProperty* L = Find(Name);
        TestTrue(FString::Printf(TEXT("%s replicates once"), Name), L && L->Condition == COND_InitialOnly);
    }
    return true;
}

// The issue's acceptance checks on the shipping module: two places at one step differ in seasonal
// light and eclipse attenuation; a late joiner rebuilds the rain; settings and the review preset
// never touch the state or history.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLocalSkyAcceptance, "HorseGame.LocalSky.TwoPlacesLateJoinAndReview",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FLocalSkyAcceptance::RunTest(const FString& Parameters)
{
    using namespace localsky;
    const planetground::Snapshot& Snap = LocalSkyTestSnapshot();
    const planet::World& W = *Snap.world;
    const Anchor Home = planetground::temperate(Snap);
    const Frame F = frame(Home);
    const Anchor Mirror = planetground::surfaceOf(V{F.up.x, F.up.y, -F.up.z});
    const Orbit O = orbit(W);
    const Sky North = sky(O, Home, 0), South = sky(O, Mirror, 0);
    TestTrue(FString::Printf(TEXT("Seasonal light: %.1f h north, %.1f h south"), North.dayHours, South.dayHours),
             North.dayHours > 12.5 && South.dayHours < 11.5);

    const Eclipse E = findEclipse(W, 160);
    if (!TestTrue(TEXT("An eclipse within 160 steps"), E.step >= 0 && E.centreSeparation < 0.2))
        return false;
    planet::World At = W;
    while (At.step < E.step)
        At.tick();
    const Frame FU = frame(E.under);
    const Anchor Far = planetground::surfaceOf((FU.up * std::cos(0.7) + FU.north * std::sin(0.7)).unit());
    const Sky Under = sky(orbit(At), E.under, E.fraction), Away = sky(orbit(At), Far, E.fraction);
    TestTrue(FString::Printf(TEXT("Eclipse attenuation: %.2f under, %.2f away"), Under.eclipse, Away.eclipse),
             Under.eclipse > 0.85 && Away.eclipse == 0 && Under.direct < Away.direct * 0.4);

    Tracker Server(W, Home);
    const int32 Rain = findStep(Server, W.step, 100, [](const Record& R) { return showers(R.conditions.fall); });
    if (!TestTrue(TEXT("Rain within 100 steps"), Rain >= 0))
        return false;
    Server.advanceTo(Rain + 30); // A server that has run on.
    Tracker Late(W, Home);
    Late.advanceTo(Rain + 1);
    State A, B;
    TestTrue(TEXT("States at the rain step"), Server.stateAt(Rain, 0.5, A) && Late.stateAt(Rain, 0.5, B));
    TestTrue(TEXT("A late joiner sees the same rain"), digest(A) == digest(B) && raining(B.conditions.fall));

    const uint64 History = Server.history().digest(Rain);
    Access Low, High, Review;
    Low.quality = 0, High.quality = 3, Review.review = true;
    const View VL = present(A, Low), VH = present(A, High), VR = present(A, Review);
    TestTrue(TEXT("Quality changes detail, not the sun or wind"),
             VL.stars < VH.stars && VL.light.sunYaw == VH.light.sunYaw && VL.wind.heading == VH.wind.heading && VL.preset == VH.preset);
    TestTrue(TEXT("Review preset is MeadowReview's afternoon"), VR.preset == Preset::Clear && VR.hour == review::kHour &&
                                                                    VR.wind.heading == review::wind().heading && VR.wind.strength == review::wind().strength);
    TestTrue(TEXT("Presenting leaves the history untouched"), Server.history().digest(Rain) == History && digest(A) == digest(B));
    return true;
}

// Catches a fog limit that lets any preset, with the strongest haze, hide the route at a gallop.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLocalSkyRoute, "HorseGame.LocalSky.RouteStaysVisible",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FLocalSkyRoute::RunTest(const FString& Parameters)
{
    const double Gallop = AHorseRunner::GaitSpeed(EHorseGait::Gallop) / 100.0;
    TestTrue(FString::Printf(TEXT("The route distance is at least eight seconds at a gallop (%.2f m/s)"), Gallop), localsky::kRouteMetres >= Gallop * 8 - 0.5);
    for (int32 P = 0; P < int32(localsky::Preset::Count); ++P)
        for (bool bCalm : {false, true})
        {
            localsky::Access A;
            A.reducedMotion = bCalm;
            const double Seen = localsky::worstVisibility(localsky::Preset(P), 0.35, A);
            TestTrue(FString::Printf(TEXT("%s%s keeps %.0f m"), UTF8_TO_TCHAR(localsky::name(localsky::Preset(P))), bCalm ? TEXT(" calm") : TEXT(""), Seen),
                     Seen >= (bCalm ? localsky::kCalmRouteMetres : localsky::kRouteMetres) - 1e-9);
        }
    return true;
}
#endif
