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

    FLanding Frames;
    TestEqual(TEXT("An observed airborne frame has no impact"), Frames.ObserveFrame(.1f, -500, true, false, 6), 0.f);
    Frames.ObserveFrame(.1f, -500, true, false, 6.1);
    TestTrue(TEXT("A final grounded state produces one landing"), Frames.ObserveFrame(.016f, 0, false, true, 6.2) > 0.f);
    TestEqual(TEXT("Further grounded frames do not repeat it"), Frames.ObserveFrame(.016f, 0, false, true, 6.21), 0.f);
    Frames.ObserveFrame(.1f, -500, true, false, 6.6);
    // Intermediate mode transitions within movement are deliberately not
    // observed; replay can land and return to falling in a single frame.
    Frames.ObserveFrame(.1f, -500, true, false, 6.7);
    TestTrue(TEXT("A transient landing does not erase the ongoing fall"), Frames.ObserveFrame(.016f, 0, false, true, 6.8) > 0.f);
    Frames.ObserveFrame(.1f, -500, true, false, 7.2);
    Frames.ObserveFrame(.1f, -500, true, false, 7.3);
    TestEqual(TEXT("Leaving walking and falling clears the pending fall"), Frames.ObserveFrame(.016f, 0, false, false, 7.4), 0.f);
    TestEqual(TEXT("Returning to ground after disable does not invent a landing"), Frames.ObserveFrame(.016f, 0, false, true, 7.5), 0.f);
    return true;
}
#endif
