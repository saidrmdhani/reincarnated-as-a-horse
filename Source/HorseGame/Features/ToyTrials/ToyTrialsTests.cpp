#include "Features/ToyTrials/TrialBallShape.h"
#include "Features/ToyTrials/TrialShelf.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTrialBallShapeTest, "HorseGame.ToyTrials.BallShape",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTrialBallShapeTest::RunTest(const FString& Parameters)
{
    const auto Shape = toytrials::ball();
    TestTrue(TEXT("The ball has complete triangles"), !Shape.empty() && Shape.size() % 3 == 0);
    for (const auto& Corner : Shape)
    {
        TestTrue(TEXT("Each vertex lies on the contact sphere"),
            FMath::Abs(lowpoly::length(Corner.at) - toytrials::BallRadius) < .001);
        TestTrue(TEXT("Triangle normals face outward"), lowpoly::dot(Corner.at, Corner.normal) > 0);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTrialShelfTest, "HorseGame.ToyTrials.Shelf",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTrialShelfTest::RunTest(const FString& Parameters)
{
    using namespace toytrials;
    TestTrue(TEXT("Unknown names return to the ball"), choice("unknown") == Shelf::Ball);
    TestTrue(TEXT("Each named candidate is selectable"), choice("Trampoline") == Shelf::Trampoline && choice("Barrel") == Shelf::Barrel);
    for (int I = int(Shelf::Barrel); I <= int(Shelf::Trampoline); ++I)
    {
        const auto Trial = static_cast<Shelf>(I);
        const auto Shape = shape(Trial);
        const auto Size = extent(Trial);
        TestTrue(TEXT("Shelf candidate has complete geometry"), !Shape.empty() && Shape.size() % 3 == 0);
        TestTrue(TEXT("Collision dimensions are positive"), Size.x > 0 && Size.y > 0 && Size.z > 0);
    }
    TestEqual(TEXT("Slow contact does not launch"), bounce(100), 0.);
    TestEqual(TEXT("Launch energy is capped"), bounce(10000), 400.);
    TestTrue(TEXT("Holder can wear a bucket"), canUse(Shelf::Bucket, true, false, false, false));
    TestTrue(TEXT("Holder can wear a barrel"), canUse(Shelf::Barrel, true, false, false, false));
    TestTrue(TEXT("Holder can eat an apple"), canUse(Shelf::Apple, true, false, false, false));
    TestFalse(TEXT("Another horse cannot use an object"), canUse(Shelf::Bucket, false, false, false, false));
    TestFalse(TEXT("A worn bucket cannot be worn twice"), canUse(Shelf::Bucket, true, true, false, false));
    TestFalse(TEXT("An eaten apple cannot be eaten twice"), canUse(Shelf::Apple, true, false, true, false));
    TestFalse(TEXT("Recovery cannot race a new use"), canUse(Shelf::Bucket, true, false, false, true));
    TestFalse(TEXT("A branch is not edible or wearable"), canUse(Shelf::Branch, true, false, false, false));
    TestEqual(TEXT("Branch bend has a hard cap"), branchTarget(10000), 24.);
    TestTrue(TEXT("Branch settles after release"), branchStep(20., 0., .1) < 20.);
    const auto Bell = bell();
    TestEqual(TEXT("Bell cue lasts half a second"), int32(Bell.size()), 11025);
    int32 Peak = 0;
    for (const auto Sample : Bell) Peak = FMath::Max(Peak, FMath::Abs(int32(Sample)));
    TestTrue(TEXT("Bell has bounded audible samples"), Peak > 0 && Peak < 9000);
    return true;
}
#endif
