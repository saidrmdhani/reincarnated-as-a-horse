#include "Features/StormScars/StormScarsActor.h"
#include "Engine/World.h"
#include "Features/GenerationField/GenerationField.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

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

// A standalone world with the 3 x 2 field and a StormScars actor the test ticks by hand: the
// actor's own load, scenario, one-shot and rebuild code, with no network and no other slice.
struct FStormScarsWorld
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    AStormScars* Scars = nullptr;

    explicit FStormScarsWorld(const StormScarsArt::FStart& Start)
    {
        genfield::Field Definition;
        Definition.layout.patchesX = 3, Definition.layout.patchesY = 2;
        FActorSpawnParameters Params;
        Params.bDeferConstruction = true;
        AGenerationField* Field = World->SpawnActor<AGenerationField>(AGenerationField::StaticClass(), FTransform::Identity, Params);
        Field->Configure(Definition);
        Field->FinishSpawning(FTransform::Identity);
        Field->DispatchBeginPlay();
        Scars = World->SpawnActor<AStormScars>(AStormScars::StaticClass(), FTransform::Identity, Params);
        Scars->Configure(Start);
        Scars->FinishSpawning(FTransform::Identity);
    }
    ~FStormScarsWorld() { World->DestroyWorld(false); }
    FStormScarsWorld(const FStormScarsWorld&) = delete;
    FStormScarsWorld& operator=(const FStormScarsWorld&) = delete;

    void Tick() { Scars->Tick(0.1f); }
    void Advance(uint32 Hours)
    {
        Scars->AdvanceHours(Hours);
        Tick();
    }
};

StormScarsArt::FStart StormScarsHeld(const TCHAR* Scenario = TEXT(""))
{
    StormScarsArt::FStart S;
    S.bSave = false, S.HourSeconds = 0, S.Scenario = Scenario;
    return S;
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStormScarsTestRebuilds, "HorseGame.StormScars.RebuildsOnlyWhenScarsChange",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FStormScarsTestRebuilds::RunTest(const FString& Parameters)
{
    // Catches: every peer deriving its scars again on the game thread for every hazard hour (and
    // for the peak bookkeeping) although nothing it shows has changed, and the opposite, a key so
    // coarse that a strike's scar or its healing never reaches the ground.
    FStormScarsWorld W(StormScarsHeld());
    W.Tick();
    if (!TestTrue(TEXT("The actor holds its ledger and terrain"), W.Scars->IsReady()))
        return false;
    const int32 Empty = W.Scars->ScarRebuilds();
    TestEqual(TEXT("An empty ledger is placed once"), Empty, 1);
    stormscars::Event Strike;
    Strike.kind = stormscars::Hazard::Lightning, Strike.intensity = 1000, Strike.radius = 0;
    if (!TestEqual(TEXT("The strike is accepted"), int32(W.Scars->Propose(Strike)), int32(stormscars::Verdict::Accepted)))
        return false;
    W.Tick();
    TestTrue(TEXT("The strike leaves a scar"), W.Scars->CountPieces(stormscars::Mark::StrikeScar) > 0);
    W.Advance(1); // The peak passes: the bridge and vegetation bookkeeping changes the ledger.
    const int32 Drawn = W.Scars->ScarRedraws(), Derived = W.Scars->ScarRebuilds();
    for (int32 Hour = 0; Hour < 20; ++Hour)
        W.Advance(1); // The scar shows on: the key follows the hour, the pieces mostly do not.
    const int32 Stretch = W.Scars->ScarRebuilds() - Derived, StretchDrawn = W.Scars->ScarRedraws() - Drawn;
    TestTrue(TEXT("A showing scar re-derives per hour"), Stretch > 0);
    TestTrue(TEXT("but redraws only when its pieces change"), StretchDrawn < Stretch);
    W.Advance(300);
    TestTrue(TEXT("The healed scar is gone"), W.Scars->Scars().empty());
    const int32 Healed = W.Scars->ScarRebuilds();
    TestTrue(TEXT("The strike, its fading and its healing were placed"), Healed > Empty + 1);
    for (uint32 Hours : {1u, 1u, 7u, 50u})
        W.Advance(Hours);
    TestEqual(TEXT("Hours after every scar healed rebuild nothing"), W.Scars->ScarRebuilds(), Healed);
    TestTrue(TEXT("The host still matches its own published scars"), W.Scars->MatchesAuthority());

    // The key itself: the peak bookkeeping leaves it alone, bridge damage the kit shows does not.
    const FStormScarsWaterFixture& Fx = StormScarsWater();
    stormscars::Ledger L;
    L.propose(stormscars::site(Fx.Terrain, stormscars::Hazard::Fire, 1, L.seed, 1), Fx.Terrain.field->layout);
    L.advance(5);
    const uint64 Before = stormscars::scarInputs(L, L.hour);
    L.events[0].bridgeSeq = stormscars::kBridgeUntouched, L.events[0].vegetation = true;
    TestEqual(TEXT("Peak bookkeeping keeps the key"), stormscars::scarInputs(L, L.hour), Before);
    L.events[0].bridgeSeq = 3;
    TestTrue(TEXT("Bridge damage changes the key"), stormscars::scarInputs(L, L.hour) != Before);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStormScarsTestIdleEffects, "HorseGame.StormScars.IdleEffectsTouchNoBatch",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FStormScarsTestIdleEffects::RunTest(const FString& Parameters)
{
    // Catches: the live-effect batches cleared and refilled every 0.1 s while no hazard is live,
    // and a batch left showing after its effect ends. A test of the memo PlaceEffects and Place
    // both write through (Show): headless automation cannot render, so PlaceEffects itself
    // returns before it reaches the memo here.
    const FStormScarsWaterFixture& W = StormScarsWater();
    stormscars::Ledger L;
    L.propose(stormscars::site(W.Terrain, stormscars::Hazard::Fire, 1, L.seed, 1), W.Terrain.field->layout);
    const std::vector<stormscars::Piece> Burning = stormscars::effects(W.Terrain, L, 1.5, 0);
    if (!TestTrue(TEXT("A rising fire has live effects"), !Burning.empty()))
        return false;
    TestTrue(TEXT("A healed fire has none"), stormscars::effects(W.Terrain, L, 500, 0).empty());

    StormScarsArt::FBatchMemo Memo;
    TestEqual(TEXT("Nothing live, nothing shown: no batch touched"), Memo.Changed({}).Num(), 0);
    const StormScarsArt::FBatches First = StormScarsArt::ToBatches(Burning);
    TestEqual(TEXT("Every live batch is written"), Memo.Changed(First).Num(), First.Num());
    TestEqual(TEXT("The same pieces touch no batch"), Memo.Changed(StormScarsArt::ToBatches(Burning)).Num(), 0);
    const StormScarsArt::FBatches Flicker = StormScarsArt::ToBatches(stormscars::effects(W.Terrain, L, 1.5, 0.35));
    TestTrue(TEXT("Moving flames rewrite their batches"), Memo.Changed(Flicker).Num() > 0);
    TestEqual(TEXT("The fire ends: each batch is cleared once"), Memo.Changed({}).Num(), Flicker.Num());
    for (int32 Tick = 0; Tick < 3; ++Tick)
        TestEqual(TEXT("Then idle ticks touch nothing"), Memo.Changed({}).Num(), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStormScarsTestScenarioRestart, "HorseGame.StormScars.RestartStagesScenarioOnce",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FStormScarsTestScenarioRestart::RunTest(const FString& Parameters)
{
    // Catches: a server restarted with the same -StormScarsScenario staging its hazards again on
    // every start until the ledger is full, and a restarted host replaying one-shots it loaded.
    const FString Dir = FPaths::ProjectSavedDir() / TEXT("Automation");
    const FString File = Dir / TEXT("StormScarsScenarioRestart.txt");
    IFileManager::Get().MakeDirectory(*Dir, true);
    auto Clean = [&] {
        for (const TCHAR* Suffix : {TEXT(""), TEXT(".tmp"), TEXT(".refused")})
            IFileManager::Get().Delete(*(File + Suffix), false, true, true);
    };
    Clean();
    StormScarsArt::FStart Start = StormScarsHeld(TEXT("Lightning+Gale"));
    Start.bSave = true, Start.File = File;
    {
        FStormScarsWorld First(Start);
        First.Tick();
        First.Advance(1);
        First.Advance(1);
        TestEqual(TEXT("The first run stages the scenario's two hazards"), int32(First.Scars->CurrentLedger().events.size()), 2);
    }
    {
        FStormScarsWorld Second(Start);
        Second.Tick();
        TestEqual(TEXT("The restarted server loads both"), int32(Second.Scars->CurrentLedger().events.size()), 2);
        for (int32 Hour = 0; Hour < 4; ++Hour)
            Second.Advance(1);
        TestEqual(TEXT("A restart stages nothing the history holds"), int32(Second.Scars->CurrentLedger().events.size()), 2);
        TestEqual(TEXT("The restarted host joins after its history"), int32(Second.Scars->JoinedAtSeq()), 2);
        TestEqual(TEXT("and replays no one-shot"), Second.Scars->OneShots(), 0);
    }
    TestEqual(TEXT("Scenario Lightning+Gale"), int32(StormScarsArt::ScenarioFrom(TEXT("Lightning+Gale")).size()), 2);
    TestEqual(TEXT("Scenario All"), int32(StormScarsArt::ScenarioFrom(TEXT("All")).size()), 8);
    stormscars::Ledger Held;
    Held.propose(stormscars::site(StormScarsWater().Terrain, stormscars::Hazard::Flood, 1, 73, 1, stormscars::Variant::Plain, stormscars::Origin::Scenario),
                 StormScarsWater().Terrain.field->layout);
    const std::vector<stormscars::Hazard> Left = stormscars::scenarioLeft(Held, {stormscars::Hazard::Flood, stormscars::Hazard::Flood, stormscars::Hazard::Gale});
    TestTrue(TEXT("Kind by kind: one flood held, one flood and the gale left"),
             Left == std::vector<stormscars::Hazard>{stormscars::Hazard::Flood, stormscars::Hazard::Gale});
    Clean();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStormScarsTestHostStrike, "HorseGame.StormScars.HostSeesFirstTickStrike",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FStormScarsTestHostStrike::RunTest(const FString& Parameters)
{
    // Catches: a listen-server host that counts a strike staged in its very first ready tick as
    // history, so the host never sees the flash its clients see.
    FStormScarsWorld W(StormScarsHeld(TEXT("Lightning")));
    W.Tick();
    if (!TestEqual(TEXT("The scenario's strike is staged in the first tick"), int32(W.Scars->CurrentLedger().events.size()), 1))
        return false;
    TestEqual(TEXT("The host joined before the strike"), int32(W.Scars->JoinedAtSeq()), 0);
    TestEqual(TEXT("The host plays the strike's one-shot"), W.Scars->OneShots(), 1);
    W.Tick();
    TestEqual(TEXT("Once"), W.Scars->OneShots(), 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStormScarsTestLargeField, "HorseGame.StormScars.SitedRadiusFitsLargeField",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FStormScarsTestLargeField::RunTest(const FString& Parameters)
{
    // Catches: a gale, tornado or surge sited on a large field with a radius over 50 m, which the
    // ledger then refuses as malformed, so the hazard never happens there.
    genfield::Field F;
    F.layout.patchesX = 16, F.layout.patchesY = 16;
    const stormscars::Terrain T = stormscars::terrainFor(F, nullptr);
    for (uint8 K = 0; K < uint8(stormscars::Hazard::Count); ++K)
    {
        const stormscars::Hazard H = stormscars::Hazard(K);
        stormscars::Ledger L;
        const stormscars::Event E = stormscars::site(T, H, 1, L.seed, 1);
        const FString Name = UTF8_TO_TCHAR(stormscars::hazardName(H));
        TestTrue(FString::Printf(TEXT("%s radius %.0f cm is at most 50 m"), *Name, E.r()), E.r() <= stormscars::kMaxRadius);
        TestEqual(FString::Printf(TEXT("%s is accepted on a 16 x 16 field"), *Name), int32(L.propose(E, F.layout)), int32(stormscars::Verdict::Accepted));
    }
    return true;
}
#endif
