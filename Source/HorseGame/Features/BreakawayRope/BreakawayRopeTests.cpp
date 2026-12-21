#include "Features/BreakawayRope/RopeRules.h"
#include "Misc/AutomationTest.h"
#include <limits>
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBreakawayRopeRules, "HorseGame.BreakawayRope.Rules", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBreakawayRopeRules::RunTest(const FString&)
{
    using namespace BreakawayRope;
    TestTrue(TEXT("Two willing endpoints connect"), CanJoin(true,true,false,true,450));
    TestFalse(TEXT("Same endpoint cannot loop"), CanJoin(true,true,true,true,450));
    TestFalse(TEXT("Uninvited endpoint rejected"), CanJoin(true,true,false,false,450));
    TestFalse(TEXT("Missing endpoint rejected"), CanJoin(true,false,false,true,450));
    TestFalse(TEXT("Overlong rope rejected"), CanJoin(true,true,false,true,701));
    TestFalse(TEXT("A negative distance is invalid"), CanJoin(true,true,false,true,-1));
    TestFalse(TEXT("A non-finite distance is invalid"), CanJoin(true,true,false,true,std::numeric_limits<double>::quiet_NaN()));
    TestEqual(TEXT("Slack applies no force"), Pull(300,100), 0.);
    TestTrue(TEXT("Strain pulls"), Pull(500,0) > 0.);
    TestFalse(TEXT("Slack has no strain indicator"), Strained(300));
    TestTrue(TEXT("Taut rope has a strain indicator"), Strained(500));
    TestFalse(TEXT("Broken rope has no strain indicator"), Strained(700));
    TestEqual(TEXT("Break removes force"), Pull(700,100), 0.);
    TestTrue(TEXT("Force bounded"), Pull(699,10000) <= MaxAcceleration);
    return true;
}
#endif
