#include "Features/PaddockMouth/PaddockRules.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPaddockBiteTest, "HorseGame.Paddock.Mouth.Reach",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPaddockBiteTest::RunTest(const FString&)
{
    for (int Angle = 0; Angle < 360; Angle += 15)
    {
        const FVector Heading = FRotator(0, Angle, 0).Vector();
        const FVector Nose = Paddock::Mouth(FVector::ZeroVector, Heading);
        TestTrue(TEXT("hay below the nose"), Paddock::Reachable(Nose - FVector(0, 0, 72), Heading));
        TestFalse(TEXT("behind the rider"), Paddock::Reachable(-Nose, Heading));
        TestFalse(TEXT("out of reach"), Paddock::Reachable(Nose * 2, Heading));
        TestFalse(TEXT("too high"), Paddock::Reachable(Nose + FVector(0, 0, 160), Heading));
        TestFalse(TEXT("outside aim cone"), Paddock::Reachable(Nose.RotateAngleAxis(55, FVector::UpVector), Heading));
    }
    return true;
}
#endif
