#include "Features/MeadowCover/MeadowCoverActor.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
// The same planner calls as Tools/MeadowCover/tests.cpp, through the module that ships them.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeadowCoverOrder, "HorseGame.MeadowCover.FlowersLeaveGrassAlone",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMeadowCoverOrder::RunTest(const FString& Parameters)
{
    const genfield::Field Field;
    meadow::Preset Without = meadow::lush();
    Without.flowers = false;
    const meadow::PatchCover Second = meadow::plan(Field, meadow::lush(), {1, 0});
    const meadow::PatchCover First = meadow::plan(Field, meadow::lush(), {0, 0});
    const meadow::PatchCover Bare = meadow::plan(Field, Without, {0, 0});
    if (!TestTrue(TEXT("Planned"), First.ok() && Second.ok() && Bare.ok()))
        return false;
    for (int32 K = 0; K < meadow::kGrassClumps; ++K)
        TestTrue(TEXT("Grass unchanged without flowers"), First.clumps[K] == Bare.clumps[K]);
    TestTrue(TEXT("Same patch in reverse order"), meadow::plan(Field, meadow::lush(), {1, 0}).clumps[0] == Second.clumps[0]);
    TestTrue(TEXT("Flowers in drifts"), First.clumps[meadow::WhiteFlowers].size() + First.clumps[meadow::YellowFlowers].size() > 10);
    int32 InKeepOut = 0;
    for (const auto& Batch : First.clumps)
        for (const meadow::Instance& I : Batch)
            InKeepOut += genfield::sample(Field, I.x, I.y).exclusion > 0;
    TestEqual(TEXT("Instances inside the keep-out"), InKeepOut, 0);
    TestTrue(TEXT("Dry is sparser"), meadow::plan(Field, meadow::dry(), {0, 0}).count() < First.count());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeadowCoverArt, "HorseGame.MeadowCover.MeshesAndFlags",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMeadowCoverArt::RunTest(const FString& Parameters)
{
    TestEqual(TEXT("Dry grass"), MeadowCoverArt::MeshPath(meadow::SeedGrass, true),
              FString(TEXT("/Game/Features/MeadowCover/SM_Meadow_SeedGrass_Dry.SM_Meadow_SeedGrass_Dry")));
    TestEqual(TEXT("Flowers have one colouring"), MeadowCoverArt::MeshPath(meadow::WhiteFlowers, true),
              MeadowCoverArt::MeshPath(meadow::WhiteFlowers, false));
    const meadow::Preset Dry = MeadowCoverArt::FromCommandLine(TEXT("-MeadowPreset=dry -MeadowFlowers=0"));
    TestTrue(TEXT("Dry without flowers"), Dry.dry && !Dry.flowers);
    TestTrue(TEXT("Lush by default"), !MeadowCoverArt::FromCommandLine(TEXT("")).dry);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeadowCoverWake, "HorseGame.MeadowCover.WakeTrailsAndRecovers",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMeadowCoverWake::RunTest(const FString& Parameters)
{
    // A gallop at 9 m/s: the wake stretches behind the horse but never beyond MaxWake.
    FVector Feet(0, 0, 0), Tail = Feet;
    for (int32 I = 0; I < 90; ++I)
    {
        Feet.X += 900 / 60.f;
        Tail = MeadowCoverArt::Wake(Tail, Feet, 1 / 60.f);
    }
    const float Stretched = FVector::Dist(Tail, Feet);
    TestTrue(TEXT("The wake trails the gallop"), Stretched > 250 && Stretched <= MeadowCoverArt::MaxWake + 0.01f);
    TestTrue(TEXT("It lies behind the horse"), Tail.X < Feet.X);
    for (int32 I = 0; I < 90; ++I)
        Tail = MeadowCoverArt::Wake(Tail, Feet, 1 / 60.f);
    TestTrue(TEXT("Grass recovers within a second and a half of stopping"), FVector::Dist(Tail, Feet) < 15);
    TestEqual(TEXT("A teleport starts a fresh wake"), MeadowCoverArt::Wake(FVector(5000, 0, 0), FVector::ZeroVector, 1 / 60.f),
              FVector::ZeroVector);
    return true;
}
#endif
