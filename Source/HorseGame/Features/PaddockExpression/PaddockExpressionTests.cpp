#include "Features/PaddockExpression/Whinny.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPaddockCallTest, "HorseGame.PaddockExpression.CallEnvelope",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPaddockCallTest::RunTest(const FString& Parameters)
{
    TestEqual(TEXT("A tap is the shortest call"), whinny::charge(.1), 0.f);
    TestEqual(TEXT("A long breath saturates"), whinny::charge(3.), 1.f);
    TestTrue(TEXT("Intermediate strength"), whinny::charge(.5) > 0 && whinny::charge(.5) < 1);
    for (double Strength : {0., .5, 1.})
        for (double Pitch : {.89, 1.091})
        {
            const auto Samples = whinny::voice(Strength, Pitch);
            TestEqual(TEXT("Duration matches visual release"), int32(Samples.size()), int32(whinny::seconds(Strength) * whinny::Rate));
            int32 Peak = 0;
            for (int16 Sample : Samples)
                Peak = FMath::Max(Peak, FMath::Abs(int32(Sample)));
            TestTrue(TEXT("Audible without hard clipping"), Peak > 1000 && Peak < 29000);
            TestTrue(TEXT("No click at either edge"), Samples.front() == 0 && FMath::Abs(int32(Samples.back())) < 20);
        }
    return true;
}
#endif
