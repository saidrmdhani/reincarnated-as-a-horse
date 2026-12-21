#include "Features/SpinJump/SpinJump.h"
#include "Misc/AutomationTest.h"
#include "Misc/NetworkVersion.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpinJumpProtocol, "HorseGame.SpinJump.ProtocolVersion",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FSpinJumpProtocol::RunTest(const FString&)
{
    const FString Version = FNetworkVersion::GetProjectVersion();
    const uint32 Current = FNetworkVersion::GetLocalNetworkVersion();
    const TCHAR* OldVersions[] = {TEXT("1.0.0.2"), TEXT("1.0.0.3")};
    for (const TCHAR* OldVersion : OldVersions)
    {
        FNetworkVersion::SetProjectVersion(OldVersion);
        const uint32 Previous = FNetworkVersion::GetLocalNetworkVersion();
        TestNotEqual(*FString::Printf(TEXT("Current project version differs from %s"), OldVersion), Version, FString(OldVersion));
        TestNotEqual(*FString::Printf(TEXT("Network checksum differs from %s"), OldVersion), Current, Previous);
    }
    FNetworkVersion::SetProjectVersion(*Version);
    return true;
}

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
    TestNotNull(TEXT("Negative takeoff age"), USpinJump::Refusal(true, false, -.1f, Window, 290, 772));
    TestNotNull(TEXT("Too late"), USpinJump::Refusal(true, false, .45f, Window, 30, 772));
    TestNotNull(TEXT("Past the top"), USpinJump::Refusal(true, false, .25f, Window, -10, 772));
    TestNotNull(TEXT("Standing still"), USpinJump::Refusal(true, false, .15f, Window, 290, 0));
    TestNull(TEXT("A repeated move can arrive within the bounded input window"),
        USpinJump::Refusal(true, false, .35f, Window + USpinJump::ServerSlackSeconds, 30, 772));
    TestNotNull(TEXT("Server rejects a move after the apex"),
        USpinJump::Refusal(true, false, .35f, Window + USpinJump::ServerSlackSeconds, -10, 772));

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
