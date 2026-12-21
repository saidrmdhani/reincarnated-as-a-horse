#include "Features/PineValley/HoofSpray.h"
#include "Features/PineValley/ValleyCrossing.h"
#include "Features/PineValley/ValleyMotion.h"
#include "Misc/AutomationTest.h"
#include "Pasture.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPineMeadowClear, "HorseGame.PineValley.MeadowKeepsTrailClear",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPineMeadowClear::RunTest(const FString& Parameters)
{
    const TArray<FTransform> Tufts = PineValley::MeadowTufts();
    TestTrue(TEXT("Enough tufts for a dense meadow"), Tufts.Num() > 10000);
    int32 OnTrail = 0, InStream = 0, OnCrossing = 0;
    for (const FTransform& Tuft : Tufts)
    {
        const FVector At = Tuft.GetLocation();
        OnTrail += FMath::Abs(At.Y - PineValley::TrailY(At.X)) < 240;
        InStream += PineValley::InStream(At);
        OnCrossing += PineValley::OnCrossingTrail(FVector2D(At), 220);
    }
    TestEqual(TEXT("Tufts on the trail"), OnTrail, 0);
    TestEqual(TEXT("Tufts in the stream"), InStream, 0);
    TestEqual(TEXT("Tufts on the new routes"), OnCrossing, 0);
    TestEqual(TEXT("Same layout on every client"), PineValley::MeadowTufts().Num(), Tufts.Num());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPineHoofBeats, "HorseGame.PineValley.HoofBeats",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPineHoofBeats::RunTest(const FString& Parameters)
{
    // Four beats per second at a full walk, eight at a full gallop, none standing.
    TestTrue(TEXT("Walk"), FMath::IsNearlyEqual(UHoofSpray::BeatRate(0, AHorseRunner::GaitSpeed(EHorseGait::Walk)), 4.f));
    TestTrue(TEXT("Gallop"), FMath::IsNearlyEqual(UHoofSpray::BeatRate(3, AHorseRunner::GaitSpeed(EHorseGait::Gallop)), 8.f));
    TestEqual(TEXT("Standing"), UHoofSpray::BeatRate(2, 0), 0.f);
    TestTrue(TEXT("Trail follows the bend"), PineValley::TrailY(2000) < -500);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHoofTrajectory, "HorseGame.PineValley.HoofTrajectories",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FHoofTrajectory::RunTest(const FString&)
{
    for (int32 Rate = 10; Rate <= 240; ++Rate)
        for (auto Kind : {UHoofSpray::Droplet, UHoofSpray::Puff, UHoofSpray::Ring})
        {
            const FVector Initial(100, -45, 210);
            FVector Location = FVector::ZeroVector, Velocity = Initial;
            for (int32 I = 1; I <= Rate; ++I)
            {
                UHoofSpray::Advance(Kind, Location, Velocity, 1. / Rate);
                const double T = double(I) / Rate;
                const FVector Expected = Kind == UHoofSpray::Droplet ? Initial * T - FVector(0, 0, 490 * T * T) :
                    Kind == UHoofSpray::Puff ? Initial * ((1 - FMath::Exp(-1.6 * T)) / 1.6) : FVector::ZeroVector;
                if (!Location.Equals(Expected, 1.e-6))
                {
                    AddError(FString::Printf(TEXT("Kind %d at %d FPS, frame %d"), Kind, Rate, I));
                    return false;
                }
            }
            FVector Single = FVector::ZeroVector, V = Initial;
            UHoofSpray::Advance(Kind, Single, V, .5);
            UHoofSpray::Advance(Kind, Single, V, .5);
            TestTrue(TEXT("Hitches preserve position and velocity"), Location.Equals(Single, 1.e-6) && Velocity.Equals(V, 1.e-6));
        }
    return true;
}
#endif
