#include "Features/StormScars/StormScarsActor.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
// The core through the module that ships it (Tools/StormScars/tests.cpp covers it in depth), plus
// the adapter's command line, replication and names.

namespace
{
struct FStormScarsWaterFixture
{
    stream::Built Built;
    stormscars::Terrain Terrain;
};

// Built once in place: the terrain points into the built field, so the fixture never moves.
const FStormScarsWaterFixture& StormScarsWater()
{
    static FStormScarsWaterFixture X;
    if (!X.Terrain.field)
    {
        genfield::Field F;
        F.layout.patchesX = 3, F.layout.patchesY = 2;
        X.Built = stream::build(F, stream::authored(F));
        X.Terrain = stormscars::terrainFor(X.Built.field, X.Built.ground.get());
    }
    return X;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStormScarsTestTravel, "HorseGame.StormScars.EachHazardChangesTravel",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FStormScarsTestTravel::RunTest(const FString& Parameters)
{
    // Catches: a hazard with no lasting evidence, or travel that does not follow it, in the module
    // build (different compiler flags from the offline tests).
    const FStormScarsWaterFixture& W = StormScarsWater();
    if (!TestTrue(TEXT("Stream built"), W.Built.ok()))
        return false;
    const stormscars::Terrain& T = W.Terrain;
    auto One = [&](stormscars::Hazard H) {
        stormscars::Ledger L;
        L.propose(stormscars::site(T, H, 1, L.seed, 1), T.field->layout);
        return L;
    };
    auto Report = [&](const stormscars::Ledger& L, uint32 Hour) { return stormscars::travel(T, L, Hour, stormscars::scars(T, L, Hour)); };
    const stormscars::Ledger Flood = One(stormscars::Hazard::Flood);
    TestEqual(TEXT("Flood closes the ford"), int32(Report(Flood, 4).ford), int32(stormscars::Ford::HighWater));
    TestTrue(TEXT("Flood keeps the raised route dry"), Report(Flood, 4).raisedClear);
    TestEqual(TEXT("Ford reopens"), int32(Report(Flood, 14).ford), int32(stormscars::Ford::Open));
    TestTrue(TEXT("Silt after the flood"), stormscars::count(stormscars::scars(T, Flood, 14), stormscars::Mark::SiltStain) > 0);
    TestEqual(TEXT("Drought exposes the bed"), int32(Report(One(stormscars::Hazard::Drought), 40).ford), int32(stormscars::Ford::ExposedBed));
    TestTrue(TEXT("Gale drops timber on the trail"), Report(One(stormscars::Hazard::Gale), 3).timberOnTrail >= 1);
    TestTrue(TEXT("Fire burns ground"), Report(One(stormscars::Hazard::Fire), 4).burned > 0);
    TestTrue(TEXT("Pioneer grass in the burn"), stormscars::count(stormscars::scars(T, One(stormscars::Hazard::Fire), 250), stormscars::Mark::PioneerGrass) > 0);
    TestTrue(TEXT("Surge floods low ground"), Report(One(stormscars::Hazard::Surge), 2).flooded > 0);
    TestTrue(TEXT("Strike scar"), stormscars::count(stormscars::scars(T, One(stormscars::Hazard::Lightning), 1), stormscars::Mark::StrikeScar) > 0);
    TestTrue(TEXT("Scree"), stormscars::count(stormscars::scars(T, One(stormscars::Hazard::Landslide), 2), stormscars::Mark::Scree) > 0);
    // A later hazard never rerolls an earlier one's pieces: the flood's own pieces keep their ids.
    stormscars::Ledger Later = Flood;
    Later.advance(2);
    Later.propose(stormscars::site(T, stormscars::Hazard::Gale, 1, Later.seed, 2), T.field->layout);
    auto FloodOnly = [](std::vector<stormscars::Piece> Pieces) {
        std::erase_if(Pieces, [](const stormscars::Piece& P) { return P.event != 1; });
        return stormscars::digest(Pieces);
    };
    TestTrue(TEXT("A second hazard was added"), Later.events.size() == 2);
    TestEqual(TEXT("Earlier pieces keep their ids"), FloodOnly(stormscars::scars(T, Later, 5)), FloodOnly(stormscars::scars(T, Flood, 5)));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStormScarsTestAdapter, "HorseGame.StormScars.ReplicationAndNames",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FStormScarsTestAdapter::RunTest(const FString& Parameters)
{
    // Catches: an event that changes on its way through replication, a ledger that is not
    // replicated, colliders named differently on two peers, and a command line read wrongly.
    const FStormScarsWaterFixture& W = StormScarsWater();
    stormscars::Ledger L;
    L.propose(stormscars::site(W.Terrain, stormscars::Hazard::Fire, 0.7, 73, 3), W.Terrain.field->layout);
    L.events[0].bridgeSeq = 5, L.events[0].vegetation = true, L.events[0].planetStep = 300;
    stormscars::Ledger Back;
    Back.hour = L.hour;
    for (const stormscars::Event& E : L.events)
        Back.events.push_back(StormScarsArt::FromRep(StormScarsArt::ToRep(E)));
    TestTrue(TEXT("Events round-trip through replication"), Back == L);
    TestEqual(TEXT("Same digest"), Back.digest(), L.digest());

    // A gale's trunk and a slide's scree together: several physical pieces, each its own name.
    stormscars::Ledger Gale;
    Gale.propose(stormscars::site(W.Terrain, stormscars::Hazard::Gale, 1, 73, 1), W.Terrain.field->layout);
    Gale.propose(stormscars::site(W.Terrain, stormscars::Hazard::Landslide, 1, 73, 1), W.Terrain.field->layout);
    const std::vector<stormscars::Piece> P = stormscars::scars(W.Terrain, Gale, 3);
    TSet<FName> Names;
    int32 Physical = 0;
    for (const stormscars::Piece& Piece : P)
        if (Piece.physical)
        {
            ++Physical;
            Names.Add(StormScarsArt::PieceName(Piece));
            const FString Name = StormScarsArt::PieceName(Piece).ToString();
            TestTrue(TEXT("Physical names start with the mark"), Name.StartsWith(TEXT("StormScars_Blowdown_")) || Name.StartsWith(TEXT("StormScars_Scree_")));
        }
    TestTrue(TEXT("A trunk and scree to collide with"), Physical > 2);
    // A moved box gets a new name, so no peer keeps a stale collider under an old one.
    for (const stormscars::Piece& Piece : P)
        if (Piece.physical)
        {
            stormscars::Piece Moved = Piece;
            Moved.box.x += 5;
            TestNotEqual(TEXT("A moved box is a new collider"), StormScarsArt::PieceName(Moved), StormScarsArt::PieceName(Piece));
            break;
        }
    TestEqual(TEXT("Unique collider names"), Names.Num(), Physical);

    const StormScarsArt::FStart S = StormScarsArt::FromCommandLine(TEXT("-StormScarsNoSave -StormScarsTestEvents -StormScarsHourSeconds=0 -StormScarsScenario=All -StormScarsSeasonHours=10"));
    TestFalse(TEXT("No save"), S.bSave);
    TestTrue(TEXT("Test events"), S.bTestEvents);
    TestEqual(TEXT("Held clock"), S.HourSeconds, 0.f);
    TestEqual(TEXT("Scenario"), S.Scenario, FString(TEXT("All")));
    TestEqual(TEXT("Season hours"), S.SeasonHours, 10);
    const StormScarsArt::FStart D = StormScarsArt::FromCommandLine(TEXT(""));
    TestTrue(TEXT("Defaults: saving, no test events"), D.bSave && !D.bTestEvents && D.HourSeconds > 0);

    AStormScars::StaticClass()->SetUpRuntimeReplicationData();
    TArray<FLifetimeProperty> Props;
    GetDefault<AStormScars>()->GetLifetimeReplicatedProps(Props);
    for (const TCHAR* Name : {TEXT("Hour"), TEXT("HourStart"), TEXT("HourSeconds"), TEXT("Events"), TEXT("ServerLedgerDigest"), TEXT("ServerScarDigest"), TEXT("ServerScarKey")})
    {
        const FProperty* Property = FindFProperty<FProperty>(AStormScars::StaticClass(), Name);
        if (!TestNotNull(FString::Printf(TEXT("%s property"), Name), Property))
            continue;
        TestNotNull(FString::Printf(TEXT("%s replicates"), Name), Props.FindByPredicate([&](const FLifetimeProperty& Lp) { return Lp.RepIndex == Property->RepIndex; }));
    }
    TestTrue(TEXT("The ledger actor replicates and is always relevant"), GetDefault<AStormScars>()->GetIsReplicated() && GetDefault<AStormScars>()->bAlwaysRelevant);
    return true;
}
#endif
