#include "Features/RideNaqeeb/RidingFeel.h"
#include "Misc/AutomationTest.h"
#include "Pasture.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
constexpr auto FeelFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRideStickResponse, "HorseGame.RideNaqeeb.StickResponse", FeelFlags)
bool FRideStickResponse::RunTest(const FString&)
{
    const float Dead = .18f;
    TestTrue(TEXT("Small diagonal drift is ignored"), FRidingInput::Stick({.12, .12}, Dead).IsNearlyZero());
    const FVector2D Half = FRidingInput::Stick({.59, 0}, Dead);
    TestTrue(TEXT("Movement increases smoothly outside the dead zone"), FMath::IsNearlyEqual(Half.X, .5, .001));
    const FVector2D Diagonal = FRidingInput::Stick({1, 1}, Dead);
    TestTrue(TEXT("Diagonal input is clamped without changing direction"),
        FMath::IsNearlyEqual(Diagonal.Size(), 1., .001) && FMath::IsNearlyEqual(Diagonal.X, Diagonal.Y, .001));
    TestTrue(TEXT("Look curve gives finer control around centre"),
        FRidingInput::Stick({.59, 0}, Dead, 1.5f).X < Half.X);
    float Reference = 0;
    for (int Rate : {30, 144})
    {
        FRidingInput Input;
        float Yaw = 0;
        for (int Frame = 0; Frame < Rate; ++Frame)
            Input.Look(Yaw, 150.f / Rate, 0, 0, false, 1.f / Rate);
        if (Rate == 30)
            Reference = Yaw;
        else
            TestTrue(TEXT("Stick look rate is frame independent"), FMath::Abs(FRotator::NormalizeAxis(Yaw - Reference)) < .01f);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRideResponse, "HorseGame.RideNaqeeb.SpringResponse", FeelFlags)
bool FRideResponse::RunTest(const FString&)
{
    for (int32 Rate = 10; Rate <= 240; ++Rate)
    {
        const float Dt = 1.f / Rate;
        Riding::FSpring Swing, Dip{0, -170}, Squash{0, -1.4f};
        float Fov = 90, Lean = 0, Lift = 0, Pitch = 0;
        float Low = 0, Compression = 0, High = 0;
        for (int32 I = 0; I < Rate; ++I)
        {
            Swing.Step(Dt, 25, 60, 8);
            Dip.Step(Dt, 0, 60, 10);
            Squash.Step(Dt, 0, 170, 14);
            Fov = Riding::Ease(Fov, 99, 2.5f, Dt);
            Lean = Riding::Ease(Lean, 13, 5, Dt);
            Lift = Riding::Ease(Lift, 26, 4, Dt);
            Pitch = Riding::Ease(Pitch, 10, 6, Dt);
            Low = FMath::Min(Low, Dip.Value);
            Compression = FMath::Min(Compression, Squash.Value);
            High = FMath::Max(High, Swing.Value);
        }
        TestTrue(TEXT("Visible landing, body and tail"),
                 Low < -9 && Low > -11 && Compression < -.05f && Compression > -.065f && High > 28 && High < 30);
        TestTrue(TEXT("Visible zoom, lean, lift and pitch"), Fov > 98 && Lean > 12 && Lift > 25 && Pitch > 9);
        Riding::FSpring Reference{0, -170};
        Reference.Step(.5f, 0, 60, 10);
        Reference.Step(.5f, 0, 60, 10);
        TestTrue(TEXT("500 ms partitions agree"), FMath::Abs(Dip.Value - Reference.Value) < .0001f);
        for (int32 I = 0; I < 6 * Rate; ++I)
        {
            Swing.Step(Dt, 0, 60, 8);
            Fov = Riding::Ease(Fov, 90, 2.5f, Dt);
            Lean = Riding::Ease(Lean, 0, 5, Dt);
            Lift = Riding::Ease(Lift, 0, 4, Dt);
            Pitch = Riding::Ease(Pitch, 0, 6, Dt);
        }
        if (Swing.Value || Swing.Velocity || Fov != 90 || Lean || Lift || Pitch)
            AddError(FString::Printf(TEXT("Residual at %d FPS, FOV %.8f"), Rate, Fov));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRideFollow, "HorseGame.RideNaqeeb.Follow", FeelFlags)
bool FRideFollow::RunTest(const FString&)
{
    for (int32 Rate = 10; Rate <= 240; ++Rate)
    {
        Riding::FFollow Follow;
        Follow.Step(FVector::ZeroVector, 0, 0, false);
        for (int32 I = 1; I <= Rate; ++I)
            Follow.Step({772. * I / Rate, 0, 0}, FRotator::NormalizeAxis(270. * I / Rate), 1.f / Rate, false);
        Follow.Step({1158, 0, 0}, 45, .5f, false);
        TestTrue(TEXT("Constant gallop and yaw through hitch"),
                 FMath::Abs(Follow.Offset.X + 772. / 9 * (1 - FMath::Exp(-13.5))) < .001 &&
                 FMath::Abs(Follow.YawOffset + 45 * (1 - FMath::Exp(-9.))) < .001);
        for (int32 I = 0; I < 3 * Rate; ++I)
            Follow.Step({1158, 0, 0}, 45, 1.f / Rate, false);
        TestTrue(TEXT("No drift at rest"), Follow.Offset.IsZero() && Follow.YawOffset == 0);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRideCuts, "HorseGame.RideNaqeeb.Cuts", FeelFlags)
bool FRideCuts::RunTest(const FString&)
{
    for (int32 Rate = 10; Rate <= 240; ++Rate)
    {
        Riding::FFollow State;
        const float Dt = 1.f / Rate;
        State.Step({0, 0, 0}, -130, Dt, false);
        State.Limit(.25f, Dt);
        TestTrue(TEXT("Title cut"), State.Step({0, 0, 0}, 0, .5f, false));
        TestTrue(TEXT("No stale arm"), State.Reach == 1 && !State.YawOffset);
        State.Step({20, 0, 0}, 4, Dt, false);
        TestTrue(TEXT("Teleport"), State.Step({2000, 0, 0}, 6, .5f, false));
        State.Step({2010, 0, 0}, 10, Dt, true);
        TestTrue(TEXT("Reduced motion disables both lags"), State.Offset.IsZero() && !State.YawOffset);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRideLookAhead, "HorseGame.RideNaqeeb.LookAhead", FeelFlags)
bool FRideLookAhead::RunTest(const FString&)
{
    const float Dt = 1.f / 60;
    for (double Pitch : {0., -16.})
    {
        const FQuat Rotation = FRotator(Pitch, 0, 0).Quaternion();
        const FVector Forward = Rotation.GetForwardVector();
        const FVector Right = Rotation.GetRightVector();
        const FVector Up = Rotation.GetUpVector();
        Riding::FFollow State;
        State.Step(FVector::ZeroVector, 0, Dt, false);
        State.Step(FVector(1, 0, 0), 0, Dt, false);
        for (int I = 0; I < 180; ++I)
            State.UpdateLead(FVector(772, 500, 0), Forward, Dt, true);
        // Test perspective projection, not just the internal offset. The
        // subject moves away from projected travel while depth stays fixed.
        const FVector SubjectFromCamera = Forward * 570 - State.Lead;
        const double Depth = FVector::DotProduct(SubjectFromCamera, Forward);
        const double ScreenX = .5 + FVector::DotProduct(SubjectFromCamera, Right) / (2 * Depth);
        const double ScreenY = .5 - FVector::DotProduct(SubjectFromCamera, Up) / (2 * Depth * .5625);
        TestTrue(TEXT("Projected lateral travel gains view ahead"), ScreenX < .485 && ScreenX > .44);
        TestTrue(TEXT("Depth does not dolly during lead"), FMath::Abs(Depth - 570) < .001);
        TestTrue(TEXT("Lead keeps subject near the centre"), ScreenY > .45 && ScreenY < .56);
        TestTrue(TEXT("Lead is bounded"), State.Lead.Size() <= 60.001);
        State.UpdateLead(FVector(772, 500, 0), Forward, Dt, false);
        TestTrue(TEXT("Front and eye views clear lead"), State.Lead.IsZero());
    }
    Riding::FFollow State;
    State.Step(FVector::ZeroVector, 0, Dt, false);
    State.Step(FVector(1, 0, 0), 0, Dt, false);
    State.UpdateLead(FVector(772, 0, 0), FVector::ForwardVector, 1, true);
    TestTrue(TEXT("Travel along a level view ray does not dolly"), State.Lead.IsNearlyZero());
    State.UpdateLead(FVector(0, 772, 0), FVector::ForwardVector, 1, true);
    TestTrue(TEXT("Lateral lead develops"), State.Lead.Y > 50);
    State.Teleported = true;
    TestTrue(TEXT("Short same-heading teleport cuts"), State.Step(FVector(61, 0, 0), 0, Dt, false));
    State.UpdateLead(FVector(0, 772, 0), FVector::ForwardVector, Dt, true);
    TestTrue(TEXT("Cut clears and holds lead for the cut frame"), State.Lead.IsZero());
    State.Step(FVector(62, 0, 0), 0, Dt, true);
    State.UpdateLead(FVector(0, 772, 0), FVector::ForwardVector, Dt, true);
    TestTrue(TEXT("Reduced motion disables lead"), State.Lead.IsZero());
    FVector Reference = FVector::ZeroVector;
    for (int Rate : {30, 144})
    {
        Riding::FFollow Other;
        Other.Step(FVector::ZeroVector, 0, Dt, false);
        Other.Step(FVector(1, 0, 0), 0, Dt, false);
        for (int Frame = 0; Frame < Rate; ++Frame)
            Other.UpdateLead(FVector(0, 772, 0), FVector::ForwardVector, 1.f / Rate, true);
        if (Rate == 30)
            Reference = Other.Lead;
        else
            TestTrue(TEXT("Lead smoothing is frame rate independent"), Other.Lead.Equals(Reference, .001));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRideTransitions, "HorseGame.RideNaqeeb.InterruptedBlends", FeelFlags)
bool FRideTransitions::RunTest(const FString&)
{
    FRandomStream Random(461);
    for (int32 Rate = 10; Rate <= 240; ++Rate)
    {
        Riding::FBlend State;
        State.Step(0, .5f, 0, 0);
        State.Step(1, 1.f / 30, 0, 0);
        State.Step(3, 1.f / 60, 0, 0);
        TestTrue(TEXT("Walk survives interrupted trot"), State.Weights[0] > .95f);
        for (int32 I = 0; I < Rate; ++I)
        {
            const int32 Next = Random.RandRange(0, 5);
            const auto Before = State;
            State.Step(Next, 1.f / Rate, .5f, 90);
            float Sum = 0;
            for (int32 J = 0; J < 6; ++J)
            {
                Sum += State.Weights[J];
                if (State.Weights[J] < 0 || FMath::Abs(State.Weights[J] - Before.Weights[J]) > 1.5f / (Rate * State.Duration) + .0001f)
                    return false;
            }
            if (FMath::Abs(Sum - 1) > .0001f)
                return false;
        }
        State.Step(5, .5f, 0, 0);
        TestEqual(TEXT("Exact standing pose"), State.Weights[5], 1.f);
        TestTrue(TEXT("Downshift cannot spin walk"), Riding::FBlend::PlayRate(772, 153) <= 1.25f);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRideHeight, "HorseGame.RideNaqeeb.Pelvis", FeelFlags)
bool FRideHeight::RunTest(const FString&)
{
    for (int32 Rate = 10; Rate <= 240; ++Rate)
    {
        Riding::FBlend State;
        for (int32 Next : {1, 4, 0, 3, 4, 5})
        {
            State.Step(Next, 1.f / Rate, Next == 4 ? .515f : 0, Next == 4 ? 90 : 0);
            TestTrue(TEXT("Cancel only the visible jump arc"), FMath::Abs(State.Offset() - State.Weights[4] * 90) < .001f);
        }
        State.Step(5, .5f, 0, 0);
        TestEqual(TEXT("No landing offset"), State.Offset(), 0.f);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRideRapid, "HorseGame.RideNaqeeb.OverlappingFeedback", FeelFlags)
bool FRideRapid::RunTest(const FString&)
{
    for (int32 Rate = 10; Rate <= 240; ++Rate)
    {
        Riding::FImpact State;
        FRidingJumpBuffer Buffer;
        float Cue = 0;
        const float Dt = 1.f / Rate;
        TestFalse(TEXT("No midair jump"), Buffer.Consume(true, false, Dt));
        TestTrue(TEXT("Queued jump fires once"), Buffer.Consume(false, true, Dt) && !Buffer.Consume(false, true, Dt));
        Buffer.Consume(true, false, Dt);
        Buffer.Consume(false, false, .5f);
        TestFalse(TEXT("Expired jump"), Buffer.Consume(false, true, Dt));
        for (int32 I = 0; I < 32; ++I)
        {
            const float Step = I % 5 ? Dt : .5f;
            State.Step(Step, true, 420);
            TestTrue(TEXT("Takeoff visible"), State.Squash.Value > .002f);
            State.Step(Step, true, -420);
            State.Step(Step, false, 0);
            Cue = Riding::GaitCue(I % 4, (I + 1) % 4, Cue, Step);
            TestTrue(TEXT("Every landing and standing cue reads"), State.Squash.Value < -.004f &&
                     State.Dip.Value < -.5f && State.Dip.Value > -11 && Cue >= 9 && Cue <= 18);
        }
        for (int32 I = 0; I < Rate * 4; ++I)
        {
            State.Step(Dt, false, 0);
            Cue = Riding::GaitCue(1, 1, Cue, Dt);
        }
        TestTrue(TEXT("Exact rest after overlapping edges"), !State.Dip.Value && !State.Dip.Velocity &&
                 !State.Squash.Value && !State.Squash.Velocity && !Cue);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRideCircle, "HorseGame.RideNaqeeb.CircularFollow", FeelFlags)
bool FRideCircle::RunTest(const FString&)
{
    FVector Reference[4];
    for (int Rate : {240, 144, 30, 2})
    {
        Riding::FFollow Follow;
        Follow.Step(FVector::ZeroVector, 0, 0, false);
        for (int I = 1; I <= 2 * Rate; ++I)
        {
            const double Angle = I * 1.5 * UE_DOUBLE_PI / Rate;
            const double Radius = 772 / (1.5 * UE_DOUBLE_PI);
            Follow.Step({Radius * FMath::Sin(Angle), Radius * (1 - FMath::Cos(Angle)), 0},
                        FRotator::NormalizeAxis(270. * I / Rate), 1.f / Rate, false);
            if (I % (Rate / 2) == 0)
            {
                const int Sample = 2 * I / Rate - 1;
                if (Rate == 240)
                    Reference[Sample] = Follow.Offset;
                TestTrue(TEXT("Same arc lag every half second"), FVector::Dist(Reference[Sample], Follow.Offset) < .1);
            }
        }
        TestTrue(TEXT("Yaw follows through wraparound"), FMath::Abs(Follow.YawOffset + 45) < .001);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRideBurst, "HorseGame.RideNaqeeb.RapidRetarget", FeelFlags)
bool FRideBurst::RunTest(const FString&)
{
    for (float Dt : {.01f, .03f})
    {
        Riding::FBlend B;
        B.Step(0, .5f, 0, 0);
        for (int I = 0; I < 30; ++I)
            B.Step(1 + I % 3, Dt, 0, 0);
        TestTrue(TEXT("Interrupted gaits release the old walk"), B.Weights[0] < (Dt < .02f ? .4f : .04f));
        B.Step(5, .3f, 0, 0);
        TestEqual(TEXT("Exact idle after the burst"), B.Weights[5], 1.f);
    }
    return true;
}
#endif
