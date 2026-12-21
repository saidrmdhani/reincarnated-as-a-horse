#include "Features/MudHoofprints/MudRules.h"
#include "Misc/AutomationTest.h"
#include <limits>

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMudRulesTest, "HorseGame.MudHoofprints.EntryAndBraking",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FMudRulesTest::RunTest(const FString& Parameters)
{
    TestEqual(TEXT("A careful crossing stays clean"), mud::intensity(200), 0.);
    TestTrue(TEXT("Fast entries drift more"), mud::drift(800) > mud::drift(400));
    TestTrue(TEXT("Drift remains bounded"), mud::drift(10000) <= 90.);
    TestEqual(TEXT("Slow entry has no braking drift"), mud::brakingDrift(200), 0.);
    TestEqual(TEXT("Braking drift remains bounded"), mud::brakingDrift(10000), 65.);
    TestFalse(TEXT("Gentle crossing cannot splash"), mud::splash(200, 400, 100));
    TestFalse(TEXT("Steady speed cannot splash"), mud::splash(800, 800, 750));
    TestTrue(TEXT("Fast braking splashes"), mud::splash(800, 800, 500));
    TestTrue(TEXT("The visible long-axis edge belongs to the patch"), mud::inside(mud::X + mud::RadiusX, mud::Y));
    TestFalse(TEXT("Dry ground immediately beyond the edge stays dry"), mud::inside(mud::X + mud::RadiusX + 1, mud::Y));
    TestFalse(TEXT("Outside the short-axis edge is dry"), mud::inside(mud::X, mud::Y + mud::RadiusY + 1));
    TestEqual(TEXT("Invalid speed produces no impulse"), mud::drift(std::numeric_limits<double>::quiet_NaN()), 0.);
    TestFalse(TEXT("Invalid braking data produces no splash"), mud::splash(800, std::numeric_limits<double>::infinity(), 0));
    return true;
}
#endif
