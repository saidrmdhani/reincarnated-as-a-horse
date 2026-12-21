#include "Features/GameFeelFeedback/FeedbackPolicy.h"
#include "Misc/AutomationTest.h"
#include <limits>

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackLanding, "HorseGame.GameFeelFeedback.Landing", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FFeedbackLanding::RunTest(const FString&)
{
    using namespace GameFeelFeedback;
    TestEqual(TEXT("Negative strength is off"), ClampStrength(-1), 0.f);
    TestEqual(TEXT("Strength is capped"), ClampStrength(2), 1.f);
    TestEqual(TEXT("Invalid strength gets the default"), ClampStrength(std::numeric_limits<float>::quiet_NaN()), .75f);
    FLanding Landing;
    Landing.Observe(.05f, -300);
    TestEqual(TEXT("A brief correction does not buzz"), Landing.Land(1), 0.f);
    Landing.Observe(.1f, -100);
    Landing.Observe(.1f, -120);
    TestEqual(TEXT("A gentle step does not buzz"), Landing.Land(2), 0.f);
    Landing.Observe(.1f, -250);
    Landing.Observe(.1f, -500);
    const float First = Landing.Land(3);
    TestTrue(TEXT("A real landing has bounded feedback"), First > .2f && First < 1.f);
    Landing.Observe(.1f, -500);
    Landing.Observe(.1f, -500);
    TestEqual(TEXT("A correction echo is suppressed"), Landing.Land(3.1), 0.f);
    Landing.Observe(.1f, -900);
    Landing.Observe(.1f, -900);
    TestEqual(TEXT("Later hard landings remain bounded"), Landing.Land(4), 1.f);
    Landing.Observe(.1f, -900);
    Landing.ResetAir();
    TestEqual(TEXT("Lost input clears the pending landing"), Landing.Land(5), 0.f);

    Landing.Observe(.1f, -500);
    Landing.Observe(.1f, -500);
    TestEqual(TEXT("A replayed landing does not create a second impact"), Landing.Land(6, true), 0.f);
    TestEqual(TEXT("A replayed landing clears stale airborne samples"), Landing.Land(6.1), 0.f);
    Landing.Observe(.1f, -500);
    Landing.Observe(.1f, -500);
    TestTrue(TEXT("A later physical landing still produces feedback"), Landing.Land(6.2) > 0.f);
    Landing.Observe(.1f, -500);
    Landing.Observe(.1f, -500);
    TestEqual(TEXT("A replay does not create an impact during cooldown"), Landing.Land(6.4, true), 0.f);
    Landing.Observe(.1f, -500);
    Landing.Observe(.1f, -500);
    TestTrue(TEXT("A replay does not extend the real-landing cooldown"), Landing.Land(6.51) > 0.f);
    return true;
}
#endif
