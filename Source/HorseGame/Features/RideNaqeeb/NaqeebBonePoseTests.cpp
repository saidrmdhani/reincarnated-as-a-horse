#include "Features/RideNaqeeb/NaqeebBonePose.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNaqeebBoneStill, "HorseGame.RideNaqeeb.BoneStill",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FNaqeebBoneStill::RunTest(const FString&)
{
    const FTransform Rest(FQuat::Identity, FVector(10, 20, 30));
    const FTransform Stride(FQuat(FVector::UpVector, UE_PI / 2), FVector(20, 40, 60));
    const FQuat Parent(FVector::UpVector, UE_PI / 2);
    const FVector ComponentShift(4, 0, 0);
    const FVector LocalShift = Parent.UnrotateVector(ComponentShift);

    const float Weights[] = {0.f, .5f, 1.f};
    const FVector Positions[] = {{20, 40, 60}, {15, 30, 45}, {10, 20, 30}};
    for (int32 I = 0; I < UE_ARRAY_COUNT(Weights); ++I)
    {
        const float Still = Weights[I];
        FTransform Result = Stride;
        NaqeebAnimation::ApplyBoneTurn(Result, Rest, Parent, FQuat::Identity, ComponentShift, Still);
        const FVector Expected = Positions[I] + LocalShift;
        TestTrue(TEXT("Gait translation blends out before the component-space overlay is added"),
                 Result.GetTranslation().Equals(Expected, .001));
        const FQuat ExpectedRotation = FQuat::Slerp(Stride.GetRotation(), Rest.GetRotation(), Still);
        TestTrue(TEXT("The existing rotation fade is preserved"), Result.GetRotation().Equals(ExpectedRotation, .001));
    }
    return true;
}
#endif
