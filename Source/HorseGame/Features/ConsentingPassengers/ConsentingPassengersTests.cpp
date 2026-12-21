#include "Features/ConsentingPassengers/PassengerRules.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPassengerConsentTest, "HorseGame.ConsentingPassengers.ConsentAndLimits",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPassengerConsentTest::RunTest(const FString& Parameters)
{
    using PassengerRules::CanJoin;
    TestTrue(TEXT("Nearby riders may join an offer"), CanJoin(true, false, false, false, false, 1, 1, 200));
    TestTrue(TEXT("A willing third horse fits"), CanJoin(true, false, false, false, false, 2, 1, 200));
    TestFalse(TEXT("A fourth horse is rejected"), CanJoin(true, false, false, false, false, 3, 1, 200));
    TestFalse(TEXT("No offer means no invitation"), CanJoin(false, false, false, false, false, 1, 1, 200));
    TestFalse(TEXT("A taken back rejects another rider"), CanJoin(true, true, false, false, false, 1, 1, 200));
    TestFalse(TEXT("Self mounts are rejected"), CanJoin(true, false, true, false, false, 1, 1, 0));
    TestFalse(TEXT("A mounted horse cannot join again"), CanJoin(true, false, false, true, false, 1, 1, 100));
    TestFalse(TEXT("A downed horse cannot mount"), CanJoin(true, false, false, false, true, 1, 1, 100));
    TestFalse(TEXT("Distant joins are rejected"), CanJoin(true, false, false, false, false, 1, 1, 321));
    TestTrue(TEXT("Join distance includes its boundary"), CanJoin(true, false, false, false, false, 1, 1, PassengerRules::JoinDistance));
    TestFalse(TEXT("Negative distance is invalid"), CanJoin(true, false, false, false, false, 1, 1, -1));
    TestFalse(TEXT("Invalid carrier depth is rejected"), CanJoin(true, false, false, false, false, 0, 1, 1));
    TestFalse(TEXT("Invalid passenger height is rejected"), CanJoin(true, false, false, false, false, 1, 0, 1));
    return true;
}
#endif
