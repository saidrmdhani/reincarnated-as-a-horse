#include "Features/PaddockToys/Balance.h"
#include "Features/PaddockToys/ToyShapes.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPaddockBalance, "HorseGame.PaddockToys.LoadAndRecovery",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPaddockBalance::RunTest(const FString& Parameters)
{
    using namespace paddocktoys;
    for (int Fps : {30,60,120})
    {
        double Pitch = 0, Speed = 0;
        for (int I=0; I<Fps*2; ++I)
            rock(Pitch, Speed, 10, 1./Fps);
        TestTrue(TEXT("A pile-up stays on its stop"), Pitch >= -10 && Pitch < -9 && FMath::Abs(Speed) < 95);
        for (int I=0; I<Fps*6; ++I)
            rock(Pitch, Speed, 0, 1./Fps);
        TestTrue(TEXT("An empty board settles level"), FMath::Abs(Pitch) < .02);
    }
    TestTrue(TEXT("No launch at the lower stop"), launch(300,400,-10,-300,true)==0);
    TestTrue(TEXT("No launch on the same end"), launch(300,400,0,300,true)==0);
    TestTrue(TEXT("Landing near the pivot transfers less energy"), launch(120,400,0,-320,true)<launch(300,400,0,-320,true));
    TestTrue(TEXT("Hay leaves faster than a horse"), launch(300,400,0,-300,true)>launch(300,400,0,-300,false));
    for (int I=1; I<=5; ++I)
        TestTrue(TEXT("Tally marks distinguish the five bales"), I==1 || bale(I).size()>bale(I-1).size());
    return true;
}
#endif
