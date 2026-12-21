#include "Features/Shallows/ShallowsActor.h"
#include "Features/Shallows/ShallowsProbe.h"
#include "Foundation/LowPolyMesh.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Net/UnrealNetwork.h"

#if WITH_DEV_AUTOMATION_TESTS
// The engine build runs the acceptance checks of Tools/Shallows/tests.cpp through the module that
// ships them, plus the adapter's request, replication and material. Each names the bug it catches.

namespace
{
std::shared_ptr<const coast::Ground> ShallowsTestCoast()
{
    genfield::Field F;
    F.layout.patchesX = 4, F.layout.patchesY = 4;
    return coast::build(F, coast::authored()).ground;
}
} // namespace

// Catches a plan that differs between the engine's compiler and the offline one's in kind or count
// (the digest itself is compared between peers by the probe), and one that rerolls on a revisit.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShallowsStablePlanTest, "HorseGame.Shallows.PlanIsStableAndOrderIndependent",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FShallowsStablePlanTest::RunTest(const FString& Parameters)
{
    const auto Coast = ShallowsTestCoast();
    const shallows::Settings S;
    const auto All = shallows::planAll(Coast, S);
    const shallows::Census C = shallows::census(All);
    TestTrue(TEXT("The authored coast grows colonies of every kit"), C.total > 500 && C.trunks > 10);
    TestTrue(TEXT("A mangrove fringe, leaning palms, a reef edge and a reed marsh"),
             C.kinds[size_t(shallows::Kind::Mangrove)] > 3 && C.kinds[size_t(shallows::Kind::LeaningPalm)] > 3 &&
                 C.kinds[size_t(shallows::Kind::ReefFan)] > 5 && C.kinds[size_t(shallows::Kind::ReedPlume)] > 10);
    for (int32 K = int32(All.size()) - 1; K >= 0; --K)
    {
        shallows::Planner Fresh(Coast, S);
        if (!TestTrue(FString::Printf(TEXT("Patch %d planned alone matches"), K), Fresh.plan(All[size_t(K)].px, All[size_t(K)].py).colonies == All[size_t(K)].colonies))
            break;
    }
    TestEqual(TEXT("Two plans agree"), shallows::digest(shallows::planAll(Coast, S)), shallows::digest(All));
    return true;
}

// Catches rooted colonies that move with the tide, and floating ones that leave the water.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShallowsAnchoredTest, "HorseGame.Shallows.RootedStayAnchoredThroughATide",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FShallowsAnchoredTest::RunTest(const FString& Parameters)
{
    genfield::Field F;
    F.layout.patchesX = 4, F.layout.patchesY = 4;
    const coast::Built Built = coast::build(F, coast::authored());
    const auto Coast = Built.ground;
    int32 Moved = 0, Off = 0, Rooted = 0;
    const int64 Start = Coast->tide().springLow();
    for (const auto& P : shallows::planAll(Coast, {}))
        for (const auto& C : P.colonies)
        {
            const bool bRooted = shallows::niche(C.kind).anchor == shallows::Anchor::Rooted;
            Rooted += bRooted;
            // The field's own surface, sampled independently of the coast's corner cache.
            const double Ground = genfield::surfaceHeight(Built.field, C.x, C.y);
            Off += FMath::Abs(C.z - Ground) >= 0.5;
            for (int64 Step = Start; Step <= Start + coast::kCycle; Step += 4)
            {
                const double Z = shallows::shownZ(*Coast, C, Step);
                const stream::Water W = Coast->waterAt(C.x, C.y, Step);
                Moved += bRooted ? FMath::Abs(Z - Ground) >= 0.5 : (W.wet ? FMath::Abs(Z - W.level) >= 0.01 : FMath::Abs(Z - Ground) >= 0.5);
            }
        }
    TestEqual(TEXT("Every root is on the built ground"), Off, 0);
    TestEqual(TEXT("Rooted colonies never move and floating ones ride the water"), Moved, 0);
    TestTrue(TEXT("There are rooted colonies to check"), Rooted > 300);
    return true;
}

// Catches reeds in fast water, life on an uninhabited seed, and life in a barren patch.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShallowsLifeTest, "HorseGame.Shallows.FastWaterOpenAndBarrenEmpty",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FShallowsLifeTest::RunTest(const FString& Parameters)
{
    const auto Coast = ShallowsTestCoast();
    shallows::Settings S;
    int32 Fast = 0;
    for (const auto& P : shallows::planAll(Coast, S))
        for (const auto& C : P.colonies)
            if (shallows::isReed(C.kind))
                for (int32 K = 0; K < 8; ++K)
                {
                    const double A = UE_DOUBLE_PI / 4 * K;
                    Fast += shallows::currentAt(*Coast, C.x + 0.85 * C.radius * FMath::Cos(A), C.y + 0.85 * C.radius * FMath::Sin(A)) >= shallows::kFastCurrent;
                }
    TestEqual(TEXT("No reed stem stands in fast water"), Fast, 0);
    shallows::Settings Dead = S;
    Dead.life.inhabited = false;
    TestEqual(TEXT("An uninhabited seed has no colonies"), shallows::census(shallows::planAll(Coast, Dead)).total, 0);
    shallows::Settings Barren = S;
    Barren.life.barren = {{2, 3}};
    TestTrue(TEXT("The lagoon patch has life"), !shallows::Planner(Coast, S).plan(2, 3).colonies.empty());
    TestTrue(TEXT("Barred, it has none"), shallows::Planner(Coast, Barren).plan(2, 3).colonies.empty());
    return true;
}

// Catches a server flag that does not reach the plan, or a barren list that parses wrongly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShallowsRequestTest, "HorseGame.Shallows.RequestReachesSettings",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FShallowsRequestTest::RunTest(const FString& Parameters)
{
    const ShallowsArt::FRequest R =
        ShallowsArt::FromCommandLine(TEXT("-ShallowsSeed=9 -ShallowsWarmth=0.25 -ShallowsUninhabited -ShallowsBarren=2,3;0,1;bad"));
    TestEqual(TEXT("Seed"), R.Seed, 9u);
    TestEqual(TEXT("Warmth"), R.Warmth, 0.25f);
    TestTrue(TEXT("Uninhabited"), R.bUninhabited);
    TestEqual(TEXT("Two barren patches"), R.Barren.Num(), 2);
    const auto Coast = ShallowsTestCoast();
    const shallows::Settings S = ShallowsArt::SettingsFor(R, 73, *Coast, nullptr);
    TestEqual(TEXT("The requested seed wins over the field's"), S.seed, uint64(9));
    TestEqual(TEXT("The requested warmth wins"), S.climate.warmth, 0.25);
    TestFalse(TEXT("Uninhabited"), S.life.inhabited);
    TestTrue(TEXT("Barren patches"), S.life.isBarren(2, 3) && S.life.isBarren(0, 1) && !S.life.isBarren(1, 1));
    const shallows::Settings Default = ShallowsArt::SettingsFor(ShallowsArt::FromCommandLine(TEXT("")), 73, *Coast, nullptr);
    TestTrue(TEXT("Defaults: the field's seed, inhabited, warm temperate"), Default.seed == 73 && Default.life.inhabited && Default.climate.warmth == 0.6);
    TestEqual(TEXT("Trunk names are stable"), ShallowsArt::TrunkName(0xabcull).ToString(), FString(TEXT("ShallowsTrunk_0000000000000abc")));
    return true;
}

// Catches the request or the server's plan not replicating, so clients plan from defaults.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShallowsReplicationTest, "HorseGame.Shallows.RequestAndPlanReplicate",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FShallowsReplicationTest::RunTest(const FString& Parameters)
{
    AShallows::StaticClass()->SetUpRuntimeReplicationData();
    TArray<FLifetimeProperty> Props;
    GetDefault<AShallows>()->GetLifetimeReplicatedProps(Props);
    auto ConditionOf = [&](const TCHAR* Name) {
        const FProperty* Property = FindFProperty<FProperty>(AShallows::StaticClass(), Name);
        const FLifetimeProperty* Found = Property ? Props.FindByPredicate([&](const FLifetimeProperty& P) { return P.RepIndex == Property->RepIndex; }) : nullptr;
        return Found ? int32(Found->Condition) : -1;
    };
    for (const TCHAR* Name : {TEXT("Seed"), TEXT("Warmth"), TEXT("bUninhabited"), TEXT("Barren")})
        TestEqual(FString::Printf(TEXT("%s replicates once"), Name), ConditionOf(Name), int32(COND_InitialOnly));
    TestEqual(TEXT("The server's plan replicates on every change"), ConditionOf(TEXT("ServerPlanned")), int32(COND_None));
    TestTrue(TEXT("Always relevant"), GetDefault<AShallows>()->bAlwaysRelevant);
    return true;
}

// The overdraw budget: catches a translucent or masked material on the colonies (each layer of
// reeds would then cost a full blend per pixel), and reed density past 16 stems a square metre.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShallowsOverdrawTest, "HorseGame.Shallows.OpaqueAndWithinOverdrawBudget",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FShallowsOverdrawTest::RunTest(const FString& Parameters)
{
    UMaterialInterface* Paint = LowPolyMesh::Paint();
    if (!TestNotNull(TEXT("The Paint material loads"), Paint))
        return false;
    TestEqual(TEXT("Colonies draw opaque"), int32(Paint->GetBlendMode()), int32(BLEND_Opaque));
    TMap<FIntPoint, int32> Stems, Clumps;
    for (const auto& P : shallows::planAll(ShallowsTestCoast(), {}))
        for (const auto& C : P.colonies)
            if (shallows::isReed(C.kind))
            {
                const FIntPoint Cell(FMath::FloorToInt(C.x / 100), FMath::FloorToInt(C.y / 100));
                Stems.FindOrAdd(Cell) += shallows::art::stemsOf(C.kind);
                Clumps.FindOrAdd(Cell) += 1;
            }
    int32 WorstStems = 0, WorstClumps = 0;
    for (const auto& [Cell, N] : Stems)
        WorstStems = FMath::Max(WorstStems, N);
    for (const auto& [Cell, N] : Clumps)
        WorstClumps = FMath::Max(WorstClumps, N);
    TestTrue(TEXT("Reeds stand in some square metres"), Stems.Num() > 20);
    TestTrue(TEXT("At most 16 stems and 2 clumps a square metre"),
             WorstStems <= shallows::kMaxReedStemsPerSquareMetre && WorstClumps <= shallows::kMaxReedClumpsPerSquareMetre);
    return true;
}
#endif
