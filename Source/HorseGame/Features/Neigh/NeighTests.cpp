#include "Features/Neigh/Neigh.h"
#include "Features/Neigh/Voice.h"
#include "Features/RideNaqeeb/RideNaqeeb.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeighRules, "HorseGame.Neigh.Rules",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FNeighRules::RunTest(const FString& Parameters)
{
    TestEqual(TEXT("A tap is weakest"), neigh::strength(.1), 0.);
    TestEqual(TEXT("A full breath"), neigh::strength(neigh::kFullBreath), 1.);
    TestTrue(TEXT("Held carries further"), neigh::reach(.2) > neigh::reach(0));
    TestTrue(TEXT("Held rings wider"), neigh::ring(.2) > neigh::ring(0));

    neigh::Other Calling;
    Calling.id = 0, Calling.at = 10, Calling.length = neigh::length(1), Calling.pitch = 1, Calling.reach = neigh::reach(1);
    Calling.distance = 500;
    TestTrue(TEXT("Tap cuts in"), neigh::answer(10.4, 0, 1, {Calling}).kind == neigh::Kind::Interrupt);
    TestTrue(TEXT("Held joins"), neigh::answer(10.4, .5, .89, {Calling}).kind == neigh::Kind::Harmony);
    TestTrue(TEXT("Alone"), neigh::answer(13, 0, 1, {Calling}).kind == neigh::Kind::Solo);

    TestFalse(TEXT("Late joiner never voices an earlier call"), neigh::shouldVoice(false, 4, 0, .01));
    TestFalse(TEXT("Stale call"), neigh::shouldVoice(true, 4, 3, neigh::kFreshSeconds + .1));
    TestTrue(TEXT("Fresh call"), neigh::shouldVoice(true, 4, 3, .1));

    neigh::Lungs Lungs;
    for (int32 I = 0; I < neigh::kBreaths; ++I)
        Lungs.spend(1);
    TestNotNull(TEXT("Out of breath"), neigh::drawRefusal(1, Lungs.at(1), 0, false));
    TestNull(TEXT("Recovered"), neigh::drawRefusal(1 + neigh::kBreathSeconds, Lungs.at(1 + neigh::kBreathSeconds), 0, false));

    // The default listener volume plays every call.
    TestTrue(TEXT("Volume"), UNeighCall::Volume() > 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeighVoice, "HorseGame.Neigh.Voice",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FNeighVoice::RunTest(const FString& Parameters)
{
    const std::vector<int16_t> Call = neigh::whinny(1, 1, neigh::length(1));
    TestEqual(TEXT("Samples"), int32(Call.size()), int32(neigh::length(1) * neigh::kSampleRate));
    int32 Top = 0;
    for (int16_t V : Call)
        Top = FMath::Max(Top, FMath::Abs(int32(V)));
    TestTrue(TEXT("Peak at -1 dBFS"), Top <= int32(neigh::kPeak * 32767) + 1 && Top > 26000);
    TestTrue(TEXT("Audible"), neigh::rms(Call) > .1);
    TestTrue(TEXT("Breath is quieter"), neigh::rms(neigh::inhale(1)) < neigh::rms(Call));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeighPose, "HorseGame.Neigh.Pose",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FNeighPose::RunTest(const FString& Parameters)
{
    const USkeletalMesh* Model = GetDefault<URideNaqeebFeature>()->Model.Get();
    if (!TestNotNull(TEXT("Naqeeb"), Model))
        return false;
    const std::vector<lowpoly::Joint> Rest = UNaqeebMesh::RestJoints(*Model);
    neigh::Body Body;
    if (!TestTrue(TEXT("Head and ears"), Body.setup(Rest)))
        return false;
    int32 Ear = INDEX_NONE;
    for (int32 I = 0; I < int32(Rest.size()); ++I)
        if (Rest[size_t(I)].name == "Ear_L")
            Ear = I;

    // A call to the horse's left: the ears turn that way on the real rig.
    neigh::Moment Listen;
    Listen.listen = 1;
    Listen.bearing = 60;
    lowpoly::Quat Placed[64];
    const std::vector<lowpoly::BoneTurn> Turns = Body.pose(Listen);
    for (int32 I = 0; I < int32(Rest.size()) && I < 64; ++I)
    {
        lowpoly::Quat Q = Rest[size_t(I)].parent >= 0 ? Placed[Rest[size_t(I)].parent] : lowpoly::Quat{};
        for (const lowpoly::BoneTurn& Turn : Turns)
            if (Turn.joint == I)
                Q = Turn.turn * Q;
        Placed[I] = Q;
    }
    const lowpoly::Vec Open = Placed[Ear].turn({-1, 0, 0});
    TestEqual(TEXT("Ears face the call"), neigh::bearing(Open), 60., 1.);
    TestTrue(TEXT("Quiet horse adds nothing"), Body.pose({}).empty());
    return true;
}
#endif
