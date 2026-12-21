#include "Features/Succession/SuccessionActor.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
// The same calls as Tools/Succession/tests.cpp, through the module that ships them, plus the
// adapter's command line, start ledger and replication.

namespace
{
genfield::Field SuccessionTestField()
{
    genfield::Field F;
    F.layout.patchesX = 6;
    return F;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuccessionTestRoute, "HorseGame.Succession.RouteCrossesFiveBiomes",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSuccessionTestRoute::RunTest(const FString& Parameters)
{
    // Catches: a route that does not cross meadow, woodland, grassland, scrub and wetland, or
    // patches that differ with build order.
    succession::Ledger L;
    L.season = 12;
    succession::Grower Forward(SuccessionTestField(), succession::stock(), succession::route(), L);
    succession::Grower Backward(SuccessionTestField(), succession::stock(), succession::route(), L);
    const char* Expected[] = {"Clearing", "MixedForest", "Prairie", "Mediterranean", "Marsh", "Riverside"};
    std::vector<uint64_t> A(6), B(6);
    for (int64_t X = 0; X < 6; ++X)
        A[size_t(X)] = Forward.grow({X, 0}).digest();
    for (int64_t X = 5; X >= 0; --X)
    {
        const succession::PatchLife Life = Backward.grow({X, 0});
        TestTrue(TEXT("Grown"), Life.ok());
        TestEqual(TEXT("Founding biome"), FString(UTF8_TO_TCHAR(Backward.registry().biomes[size_t(Life.founding)].name.c_str())), FString(Expected[X]));
        B[size_t(X)] = Life.digest();
    }
    TestTrue(TEXT("Order never changes a patch"), A == B);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuccessionTestClimate, "HorseGame.Succession.ShortWeatherKeepsBiomes",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSuccessionTestClimate::RunTest(const FString& Parameters)
{
    // Catches: a biome label that follows one dry season instead of the long-term average.
    succession::Ledger L;
    L.season = 10;
    L.addSpell({4, 5, -0.6, 0.1});
    succession::Grower G(SuccessionTestField(), succession::stock(), succession::route(), L);
    for (int64_t X = 0; X < 6; ++X)
        for (uint32 S = 0; S <= 10; ++S)
            TestEqual(TEXT("Label kept through a dry season"), G.biomeAt({X, 0}, S), G.foundingBiome({X, 0}));
    succession::Ledger Long;
    Long.season = 80;
    Long.addSpell({4, 80, -0.35, 0});
    succession::Grower Dry(SuccessionTestField(), succession::stock(), succession::route(), Long);
    TestEqual(TEXT("Twenty dry years relabel the woodland"), Dry.biomeAt({1, 0}, 80), Dry.registry().biomeIndex("Prairie"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuccessionTestGraze, "HorseGame.Succession.GrazingAndReload",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSuccessionTestGraze::RunTest(const FString& Parameters)
{
    // Catches: a bite accepted twice, off the field or on the trail; an eaten plant that returns
    // after a save and load; a stale removed-plant file (a crash between the two writes) losing
    // the ledger's history instead of being reported.
    const genfield::Field F = SuccessionTestField();
    succession::Ledger L;
    L.season = 5;
    succession::Grower G(F, succession::stock(), succession::route(), L);
    std::vector<succession::PatchLife> Lives;
    for (int64_t X = 0; X < 6; ++X)
        Lives.push_back(G.grow({X, 0}));
    std::vector<const succession::PatchLife*> Refs;
    for (const auto& Life : Lives)
        Refs.push_back(&Life);
    // Beside a flower, so the bite eats a plant the reload must keep gone.
    succession::GrazeResult Bite;
    for (const succession::Cover& C : Lives[0].cover)
        if (C.layer == biome::Flowers && C.showing && !Bite.eaten)
            Bite = succession::grazeAt(F, L, Refs, C.x, C.y);
    if (!TestTrue(TEXT("A meadow bite beside a flower is accepted and eats a plant"), Bite.accepted && Bite.eaten != 0))
        return false;
    TestTrue(TEXT("Recorded"), succession::Grower::applyGraze(L, Bite).empty());
    TestFalse(TEXT("The same spot is refused"), succession::grazeAt(F, L, Refs, Bite.x + 20, Bite.y).accepted);
    TestFalse(TEXT("Off the field is refused"), succession::grazeAt(F, L, Refs, -2000, 0).accepted);
    const double PathY = F.layout.originY + genfield::detail::pathCentre(F.layout, 2500);
    TestFalse(TEXT("The trail is refused"), succession::grazeAt(F, L, Refs, F.layout.originX + 2500, PathY).accepted);
    L.advance(30);
    // What the server grows before it saves.
    const uint64 Expected = succession::Grower(F, succession::stock(), succession::route(), L).grow({0, 0}).digest();
    const std::string LedgerText = succession::saveLedger(L), RemovedText = succession::saveRemoved(L);
    const std::optional<succession::Ledger> Back = succession::loadLedger(LedgerText, RemovedText, L.seed);
    if (!TestTrue(TEXT("Saved ledger loads"), Back.has_value()))
        return false;
    TestTrue(TEXT("Round trip"), *Back == L);
    succession::Grower After(F, succession::stock(), succession::route(), *Back);
    const succession::PatchLife Meadow = After.grow({0, 0});
    TestEqual(TEXT("Reload grows the meadow the server grew before saving"), Meadow.digest(), Expected);
    TestTrue(TEXT("The eaten plant stays gone"), Meadow.findCover(Bite.eaten) == nullptr && Meadow.findTree(Bite.eaten) == nullptr);
    succession::Ledger Fewer = L;
    Fewer.removed = streaming::EditRecord{};
    std::string Why, Note;
    const std::optional<succession::Ledger> Stale = succession::loadLedger(LedgerText, succession::saveRemoved(Fewer), L.seed, &Why, &Note);
    TestTrue(TEXT("A stale removed-plant file keeps the ledger's history"), Stale.has_value() && *Stale == L);
    TestFalse(TEXT("and is reported for rewriting"), Note.empty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuccessionTestAdapter, "HorseGame.Succession.CommandLineAndReplication",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSuccessionTestAdapter::RunTest(const FString& Parameters)
{
    // Catches: flags that are not read, a scenario that adds nothing, and ledger state that does
    // not replicate (late joiners would grow a different forest).
    const SuccessionArt::FStart Start = SuccessionArt::FromCommandLine(TEXT("-SuccessionRoute=0 -SuccessionSeasons=30 -SuccessionScenario=History -SuccessionSeasonSeconds=12 -SuccessionNoSave"));
    TestFalse(TEXT("Route off"), Start.bRoute);
    TestEqual(TEXT("Seasons"), int32(Start.Seasons), 30);
    TestEqual(TEXT("Scenario"), Start.Scenario, FString(TEXT("History")));
    TestEqual(TEXT("Season seconds"), Start.SeasonSeconds, 12.f);
    TestFalse(TEXT("No save"), Start.bSave);
    const succession::Ledger L = SuccessionArt::StartLedger(Start, 73, genfield::Layout{});
    TestEqual(TEXT("History scenario: one drought"), int32(L.spells.size()), 1);
    TestEqual(TEXT("History scenario: a gale and a fire"), int32(L.disturbances.size()), 2);
    TestEqual(TEXT("Season kept"), int32(L.season), 30);
    TestTrue(TEXT("Defaults: route on, saving on"), SuccessionArt::FromCommandLine(TEXT("")).bRoute && SuccessionArt::FromCommandLine(TEXT("")).bSave);

    ASuccession::StaticClass()->SetUpRuntimeReplicationData();
    TArray<FLifetimeProperty> Props;
    GetDefault<ASuccession>()->GetLifetimeReplicatedProps(Props);
    for (const TCHAR* Name : {TEXT("Season"), TEXT("Spells"), TEXT("Disturbances"), TEXT("Removals"), TEXT("ServerLedgerDigest"), TEXT("ServerDigest"), TEXT("ServerDigestLedger"), TEXT("bRoute")})
    {
        const FProperty* Property = FindFProperty<FProperty>(ASuccession::StaticClass(), Name);
        if (!TestNotNull(FString::Printf(TEXT("%s property"), Name), Property))
            continue;
        const FLifetimeProperty* Found = Props.FindByPredicate([&](const FLifetimeProperty& P) { return P.RepIndex == Property->RepIndex; });
        TestNotNull(FString::Printf(TEXT("%s replicates"), Name), Found);
    }
    TestTrue(TEXT("The surface replicates"), GetDefault<ASuccession>()->GetIsReplicated());
    USuccessionGrazer::StaticClass()->SetUpRuntimeReplicationData();
    TArray<FLifetimeProperty> GrazerProps;
    GetDefault<USuccessionGrazer>()->GetLifetimeReplicatedProps(GrazerProps);
    for (const TCHAR* Name : {TEXT("Accepted"), TEXT("Refused")})
    {
        const FProperty* Property = FindFProperty<FProperty>(USuccessionGrazer::StaticClass(), Name);
        if (!TestNotNull(FString::Printf(TEXT("Grazer %s property"), Name), Property))
            continue;
        TestNotNull(FString::Printf(TEXT("Grazer %s replicates"), Name),
                    GrazerProps.FindByPredicate([&](const FLifetimeProperty& P) { return P.RepIndex == Property->RepIndex; }));
    }
    return true;
}
#endif
