#include "Features/SpinJump/SpinJump.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpinJumpRules, "HorseGame.SpinJump.Rules",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSpinJumpRules::RunTest(const FString& Parameters)
{
    constexpr float Gravity = 980;
    constexpr float Ordinary = 420; // AHorseRunner's JumpZVelocity
    const float Window = USpinJump::DoubleTapSeconds;

    // A boost reaches the same apex from anywhere on the way up.
    for (const float Rise : {0.f, 40.f, 80.f})
    {
        const float Speed = USpinJump::BoostSpeed(Rise, Gravity);
        TestEqual(TEXT("Apex"), Rise + Speed * Speed / (2 * Gravity), USpinJump::ApexHeight, .5f);
    }
    TestTrue(TEXT("More than twice an ordinary jump"), USpinJump::ApexHeight > 2 * Ordinary * Ordinary / (2 * Gravity));
    TestEqual(TEXT("No boost above the apex"), USpinJump::BoostSpeed(250, Gravity), 0.f);

    TestNull(TEXT("Second tap on the way up"), USpinJump::Refusal(true, false, .15f, Window, 290, 772));
    TestNotNull(TEXT("On the ground"), USpinJump::Refusal(false, false, .15f, Window, 290, 772));
    TestNotNull(TEXT("Already boosted"), USpinJump::Refusal(true, true, .15f, Window, 290, 772));
    TestNotNull(TEXT("Too late"), USpinJump::Refusal(true, false, .45f, Window, 30, 772));
    TestNotNull(TEXT("Past the top"), USpinJump::Refusal(true, false, .25f, Window, -10, 772));
    TestNotNull(TEXT("Standing still"), USpinJump::Refusal(true, false, .15f, Window, 290, 0));
    TestNull(TEXT("Server allows latency"), USpinJump::Refusal(true, false, .45f, Window + USpinJump::ServerSlackSeconds, 30, 772));
    TestNull(TEXT("A delayed request can arrive shortly after the apex"),
        USpinJump::Refusal(true, false, .45f, Window + USpinJump::ServerSlackSeconds,
                           USpinJump::ServerValidationVelocity(-40, Gravity), 772));
    TestNotNull(TEXT("Server still rejects a request far beyond the apex"),
        USpinJump::Refusal(true, false, .45f, Window + USpinJump::ServerSlackSeconds,
                           USpinJump::ServerValidationVelocity(-300, Gravity), 772));

    TestEqual(TEXT("Spin starts straight"), USpinJump::SpinAngle(0), 0.f);
    TestEqual(TEXT("Spin ends after one turn"), USpinJump::SpinAngle(1), 360.f);
    float Last = 0;
    for (int32 Step = 1; Step <= 20; ++Step)
    {
        const float Angle = USpinJump::SpinAngle(Step / 20.f);
        TestTrue(TEXT("Spin only turns forward"), Angle >= Last);
        Last = Angle;
    }
    TestEqual(TEXT("Head straight when idle"), GetDefault<USpinJump>()->HeadAngle(), 0.f);
    return true;
}
#endif
