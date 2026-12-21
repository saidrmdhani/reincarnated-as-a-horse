#include "Features/PaddockFlop/FlopMotion.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPaddockFlopRules, "HorseGame.PaddockFlop.ConsentAndMotion",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPaddockFlopRules::RunTest(const FString& Parameters)
{
    using namespace PaddockFlopMotion;
    using Pose = EPaddockPosture;
    for (Pose State : {Pose::Standing, Pose::Limp, Pose::Towed, Pose::Braced})
        TestFalse(TEXT("unavailable or occupied"), CanTow(State, false, 270, 0));
    TestFalse(TEXT("cannot form a cycle"), CanTow(Pose::Tail, true, 270, 0));
    TestFalse(TEXT("out of range"), CanTow(Pose::Tail, false, 550, 0));
    TestFalse(TEXT("protected on release"), CanTow(Pose::Tail, false, 270, .3));
    TestTrue(TEXT("willing and free"), CanTow(Pose::Tail, false, 270, 0));

    const FVector Up = FVector::UpVector, Z = FVector::ZeroVector;
    const FVector Slope = FVector(.4, 0, 1.).GetSafeNormal();
    const double Dt = 1. / 90.;
    TestTrue(TEXT("slack gives no push"), Advance(Z, Up, FVector(20, 0, 0), -980, Dt).IsZero());
    TestTrue(TEXT("tail pulls"), Advance(Z, Up, FVector(95, 0, 0), -980, Dt).X > 0);
    TestTrue(TEXT("downhill motion"), Advance(Z, Slope, Z, -980, Dt).X > 0);
    TestTrue(TEXT("speed capped"), Advance(FVector(1800, 0, 0), Z, Z, -980, Dt).Size() < 1361);
    FVector V(350, 0, 0);
    for (int32 Step = 0; Step < 450; ++Step)
        V = Advance(V, Up, Z, -980, Dt);
    TestTrue(TEXT("eventually settles"), V.IsZero());
    return true;
}
#endif
