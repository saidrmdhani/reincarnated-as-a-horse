#include "Features/Watercourse/WatercourseActor.h"
#include "Misc/AutomationTest.h"
#include "Net/UnrealNetwork.h"

#if WITH_DEV_AUTOMATION_TESTS
// The engine build runs the acceptance checks from Tools/Watercourse/tests.cpp through the module that
// ships them, plus the adapter's own translation and replication. Each names the bug it catches.

namespace
{
genfield::Field WatercourseTestField(int32 X = 4, int32 Y = 4)
{
    genfield::Field F;
    F.layout.patchesX = X, F.layout.patchesY = Y;
    return F;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWatercourseFitsTest, "HorseGame.Watercourse.NetworkFitsAboveTheFloor",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWatercourseFitsTest::RunTest(const FString& Parameters)
{
    const course::Built Built = course::build(WatercourseTestField(), course::authored());
    if (!TestTrue(TEXT("4 x 4 builds"), Built.ok()))
        return false;
    // A bed below the arena floor would vanish under the floor plane.
    TestTrue(TEXT("Every bed stays above the arena floor"), Built.ground->lowestBed() >= 5);
    TestFalse(TEXT("3 x 2 is refused"), course::build(WatercourseTestField(3, 2), course::authored()).ok());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWatercourseConfluenceTest, "HorseGame.Watercourse.TributariesMeetAndFallIntoAPool",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWatercourseConfluenceTest::RunTest(const FString& Parameters)
{
    const course::Built Built = course::build(WatercourseTestField(), course::authored());
    if (!TestTrue(TEXT("builds"), Built.ok()))
        return false;
    const course::Ground& G = *Built.ground;
    const course::Trace A = course::follow(G, 0), B = course::follow(G, G.rillReach());
    TestTrue(TEXT("Both tributaries end in the same pool and leave by the spillway"), A.terminalPool >= 0 && A.terminalPool == B.terminalPool && A.leavesField && B.leavesField);
    for (int32 Step : {1, 30, 90})
    {
        const course::Flow F = G.flowOf(G.replay(course::Season::Cycle, Step));
        // A step in the water at a junction (water running uphill into a confluence).
        for (const course::Junction& J : G.junctions())
        {
            double Lo = 1e300, Hi = -1e300;
            for (int32 R : J.in)
                if (F.wet(R))
                    Lo = FMath::Min(Lo, F.level[size_t(R)].back()), Hi = FMath::Max(Hi, F.level[size_t(R)].back());
            for (int32 R : J.out)
                if (F.wet(R))
                    Lo = FMath::Min(Lo, F.level[size_t(R)].front()), Hi = FMath::Max(Hi, F.level[size_t(R)].front());
            TestTrue(FString::Printf(TEXT("Levels meet at the junction at step %d"), Step), Hi < Lo + 0.01 || Lo > Hi);
        }
        // Islands do not hide a gap: both arms wet all along while water flows.
        if (F.wet(G.island()))
            for (int32 Arm : {G.island(), G.island() + 1})
            {
                bool bWhole = true;
                for (const course::P2& P : G.reaches()[size_t(Arm)].line.p)
                    bWhole &= G.water(P.x, P.y, F).wet;
                TestTrue(FString::Printf(TEXT("Braid arm %d is wet along its length at step %d"), Arm, Step), bWhole);
            }
        const course::Falls& Fall = G.falls();
        if (F.wet(Fall.fromReach))
        {
            const stream::Water Foot = G.water(Fall.footX + Fall.dirX * 30, Fall.footY + Fall.dirY * 30, F);
            TestTrue(TEXT("The falls land in deep water in the plunge pool"), Foot.wet && Foot.depth > 40 &&
                                                                              G.pools()[size_t(Fall.toPool)].kind == course::PoolKind::PlungePool);
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWatercourseSinkTest, "HorseGame.Watercourse.InlandSinkStaysInland",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWatercourseSinkTest::RunTest(const FString& Parameters)
{
    const course::Built Closed = course::build(WatercourseTestField(), course::authored(false));
    const course::Built Open = course::build(WatercourseTestField(), course::authored(true));
    if (!TestTrue(TEXT("both build"), Closed.ok() && Open.ok()))
        return false;
    course::State C = Closed.ground->initial(), O = Open.ground->initial();
    for (int32 K = 0; K < 300; ++K)
        Closed.ground->advance(C, 1), Open.ground->advance(O, 1);
    // A spillway out of a closed basin, or water leaking out of it.
    TestFalse(TEXT("A closed basin never leaves the field"), course::follow(*Closed.ground, 0).leavesField);
    TestEqual(TEXT("A closed basin never spills"), C.outflow, 0.0);
    TestTrue(TEXT("A valid outlet spills"), O.outflow > 0);
    // The adapter's switch reaches the authored hydrology.
    WatercourseArt::FRequest Request;
    Request.bClosed = true;
    TestFalse(TEXT("-WatercourseClosed closes the test basin"), WatercourseArt::HydrologyFor(WatercourseTestField(), Request, nullptr).outlet);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWatercourseBudgetTest, "HorseGame.Watercourse.DryingAndRewettingConserveWater",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWatercourseBudgetTest::RunTest(const FString& Parameters)
{
    const course::Built Built = course::build(WatercourseTestField(), course::authored());
    if (!TestTrue(TEXT("builds"), Built.ok()))
        return false;
    const course::Ground& G = *Built.ground;
    course::State S = G.initial();
    double Before = S.stored();
    bool bLedger = true, bNeverMade = true;
    for (int32 K = 0; K < 200; ++K)
    {
        const double W = course::wetness(course::Season::DryThenWet, K);
        G.advance(S, W);
        bLedger &= FMath::Abs(S.stored() + S.outflow + S.evaporated + S.soaked - (S.initial + S.rained)) < 1e-9 * (1 + S.initial + S.rained);
        if (W == 0)
            bNeverMade &= S.stored() <= Before + 1e-12;
        Before = S.stored();
    }
    TestTrue(TEXT("Every step balances the ledger"), bLedger);
    TestTrue(TEXT("Drying never creates water"), bNeverMade);
    // Catches a client whose catch-up differs from the server's run: the server advances step by step,
    // a client catches up in jumps, through a rewind, and a late joiner from nothing.
    course::State Client, Late;
    for (int32 To : {7, 7, 64, 30, 200})
        G.catchUp(Client, course::Season::DryThenWet, To);
    G.catchUp(Late, course::Season::DryThenWet, 200);
    TestEqual(TEXT("A client catching up in jumps matches the running server"), course::stateDigest(G, Client), course::stateDigest(G, S));
    TestEqual(TEXT("A late joiner matches the running server"), course::stateDigest(G, Late), course::stateDigest(G, S));
    TestNotEqual(TEXT("The state digest tells consecutive steps apart"), course::stateDigest(G, G.replay(course::Season::DryThenWet, 199)),
                 course::stateDigest(G, S));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWatercourseWetlandTest, "HorseGame.Watercourse.WetlandHasAFirmEdge",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWatercourseWetlandTest::RunTest(const FString& Parameters)
{
    const course::Built Built = course::build(WatercourseTestField(), course::authored());
    if (!TestTrue(TEXT("builds"), Built.ok()))
        return false;
    const course::Ground& G = *Built.ground;
    const course::Wetland& W = G.wetland();
    const course::Pool& M = G.pools()[size_t(W.pool)];
    const course::Flow F = G.flowOf(G.initial());
    const std::vector<course::Blocker> Walls = G.blockers();
    TestTrue(TEXT("The bog has walls"), Walls.size() > 8);
    // A wall on the firm edge would stop a horse that should be allowed to stand there.
    for (const course::Blocker& Wall : Walls)
    {
        FVector Extent;
        const FTransform At = WatercourseArt::WallTransform(Wall, Extent);
        for (int32 Corner = 0; Corner < 4; ++Corner)
        {
            const FVector Local((Corner & 1) ? Extent.X : -Extent.X, (Corner & 2) ? Extent.Y : -Extent.Y, 0);
            const FVector P = At.TransformPosition(Local);
            TestTrue(TEXT("Each wall corner stands on soft ground"), course::detail::nearest(M.spine, P.X, P.Y).distance <= W.soft + 1e-3);
        }
    }
    const course::P2 Mid{(M.spine.p.front().x + M.spine.p.back().x) / 2, (M.spine.p.front().y + M.spine.p.back().y) / 2};
    const double Ux = M.spine.p.back().x - M.spine.p.front().x, Uy = M.spine.p.back().y - M.spine.p.front().y, L = FMath::Sqrt(Ux * Ux + Uy * Uy);
    const double Nx = -Uy / L, Ny = Ux / L;
    for (int32 Side : {-1, 1})
    {
        const double X = Mid.x + Nx * W.crest * Side, Y = Mid.y + Ny * W.crest * Side;
        TestTrue(TEXT("The crest is firm"), G.footing(X, Y, F) == course::Footing::Firm);
        TestTrue(TEXT("The crest stands above the marsh"), G.height(X, Y) > F.pool[size_t(W.pool)] + 15);
    }
    TestTrue(TEXT("The middle is soft"), G.footing(Mid.x, Mid.y, F) == course::Footing::Soft);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWatercourseQuietTest, "HorseGame.Watercourse.DryChannelsFallSilent",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWatercourseQuietTest::RunTest(const FString& Parameters)
{
    const course::Built Built = course::build(WatercourseTestField(), course::authored());
    if (!TestTrue(TEXT("builds"), Built.ok()))
        return false;
    const course::Ground& G = *Built.ground;
    const course::Flow Wet = G.flowOf(G.replay(course::Season::Wet, 10));
    const course::Flow Dry = G.flowOf(G.replay(course::Season::Dry, 150));
    TestTrue(TEXT("Wet water has effects and voices"), !G.effects(Wet).empty() && !G.voices(Wet).empty());
    TestTrue(TEXT("Dry channels have no voices"), G.voices(Dry).empty());
    int32 Moving = 0;
    for (const course::Effect& E : G.effects(Dry))
        Moving += E.reach >= 0 || E.kind == course::Effect::Mist || E.kind == course::Effect::SplashFan;
    TestEqual(TEXT("Dry channels have no foam, spray or mist"), Moving, 0);
    // Effects point with the current.
    for (const course::Effect& E : G.effects(Wet))
        if (E.reach >= 0)
        {
            const stream::Water W = G.water(E.x, E.y, Wet);
            if (W.wet)
                TestTrue(TEXT("An effect points downstream"), E.dirX * W.currentX + E.dirY * W.currentY > 0.7);
        }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWatercourseRequestTest, "HorseGame.Watercourse.RequestAndReplication",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWatercourseRequestTest::RunTest(const FString& Parameters)
{
    const WatercourseArt::FRequest R =
        WatercourseArt::FromCommandLine(TEXT("-WatercourseSeed=9 -WatercourseSeason=DryThenWet -WatercourseStep=40 -WatercourseRate=0.5 -WatercourseClosed"));
    TestEqual(TEXT("Seed"), R.Seed, 9u);
    TestEqual(TEXT("Season"), int32(R.Season), int32(course::Season::DryThenWet));
    TestEqual(TEXT("Step"), R.Step, 40);
    TestEqual(TEXT("Rate"), R.Rate, 0.5f);
    TestTrue(TEXT("Closed"), R.bClosed);
    const WatercourseArt::FRequest D = WatercourseArt::FromCommandLine(TEXT("-WatercourseStep=-5 -WatercourseRate=999"));
    TestEqual(TEXT("A negative step clamps to 0"), D.Step, 0);
    TestEqual(TEXT("The rate clamps to a minute"), D.Rate, 60.f);
    // The request goes once; the clock and ground digest follow every change.
    AWatercourse::StaticClass()->SetUpRuntimeReplicationData();
    TArray<FLifetimeProperty> Props;
    GetDefault<AWatercourse>()->GetLifetimeReplicatedProps(Props);
    auto ConditionOf = [&](const TCHAR* Name) {
        const FProperty* Property = FindFProperty<FProperty>(AWatercourse::StaticClass(), Name);
        const FLifetimeProperty* Found = Property ? Props.FindByPredicate([&](const FLifetimeProperty& P) { return P.RepIndex == Property->RepIndex; }) : nullptr;
        return Found ? int32(Found->Condition) : -1;
    };
    TestEqual(TEXT("Seed replicates once"), ConditionOf(TEXT("Seed")), int32(COND_InitialOnly));
    TestEqual(TEXT("Season replicates once"), ConditionOf(TEXT("Season")), int32(COND_InitialOnly));
    TestEqual(TEXT("The clock replicates on every change"), ConditionOf(TEXT("Clock")), int32(COND_None));
    TestEqual(TEXT("The ground digest replicates"), ConditionOf(TEXT("ServerGroundDigest")), int32(COND_None));
    // Wall transforms keep the plan's yaw and size.
    course::Blocker B;
    B.x = 10, B.y = 20, B.z = 30, B.yaw = 45, B.halfLength = 50;
    FVector Extent;
    const FTransform T = WatercourseArt::WallTransform(B, Extent);
    TestTrue(TEXT("Wall extent"), Extent.Equals(FVector(50, course::kBlockerHalfWidth, course::kBlockerHalfHeight)));
    TestTrue(TEXT("Wall yaw"), FMath::IsNearlyEqual(T.Rotator().Yaw, 45.0, 1e-3));
    return true;
}

#endif
