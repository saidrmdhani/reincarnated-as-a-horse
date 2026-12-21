#include "Features/Succession/SuccessionActor.h"
#include "Features/WarmRegions/WarmRegionsActor.h"
#include "Misc/AutomationTest.h"
#include "Net/UnrealNetwork.h"

#if WITH_DEV_AUTOMATION_TESTS
// The same calls as Tools/WarmRegions/tests.cpp, through the module that ships them, plus the
// adapter's command line, Succession hook and replication.

namespace
{
const warm::PlanetRide& WarmRegionsTestRide()
{
    static const planetground::Snapshot Snap = planetground::simulate(73, 4, 240);
    static const warm::PlanetRide Ride = [] {
        genfield::Field F;
        F.layout.patchesX = 6;
        return warm::ridePlanet(*Snap.world, F);
    }();
    return Ride;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWarmRegionsTestRide, "HorseGame.WarmRegions.RainShadowRide",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWarmRegionsTestRide::RunTest(const FString& Parameters)
{
    // Catches: a ride that is not the planet's rain shadow (forest windward, dunes and a spring-fed
    // basin in the lee), or a spring and pan the planet does not hold.
    const warm::PlanetRide& R = WarmRegionsTestRide();
    if (!TestTrue(TEXT("seed 73 has a warm rain shadow"), R.ok()))
        return false;
    const char* Expected[] = {"Rainforest", "CloudForest", "Temperate", "StoneDesert", "DuneDesert", "Oasis"};
    for (int64 X = 0; X < 6; ++X)
        TestEqual(FString::Printf(TEXT("patch %lld"), (long long)X), FString(warm::regionName(R.ride->patchRegion(X))), FString(Expected[X]));
    TestEqual(TEXT("one spring"), int32(R.ride->springs().size()), 1);
    TestEqual(TEXT("one pan at the closed basin"), int32(R.ride->pans().size()), 1);
    TestTrue(TEXT("dunes in the dune desert"), !R.ride->dunes().empty());
    for (const warm::Spring& S : R.ride->springs())
        TestTrue(TEXT("the spring is the planet's"), R.ride->climate(S.x).spring >= 0.5);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWarmRegionsTestHook, "HorseGame.WarmRegions.SuccessionHookAndRegistry",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWarmRegionsTestHook::RunTest(const FString& Parameters)
{
    // Catches: settings applied to a field the ride was not made for, warm biomes that fail
    // Succession's validation, or forest forms growing outside wet warm ground.
    const warm::PlanetRide& R = WarmRegionsTestRide();
    if (!R.ok())
        return false;
    succession::Settings Other = succession::route();
    genfield::Field Elsewhere = R.ride->base();
    Elsewhere.layout.originX += 1000;
    TestFalse(TEXT("another field is left alone"), WarmRegionsArt::ApplyRide(Other, Elsewhere, R.ride));
    TestFalse(TEXT("its settings keep the route"), Other.bands.empty() || bool(Other.habitat));
    succession::Settings Set = succession::route();
    TestTrue(TEXT("the ride's own field takes the warm settings"), WarmRegionsArt::ApplyRide(Set, warm::warmField(R.ride), R.ride));
    TestTrue(TEXT("the habitat hook is set"), bool(Set.habitat));
    succession::Registry Reg = succession::stock();
    warm::registerWith(Reg);
    TestTrue(TEXT("the warm registry validates"), Reg.validate().empty());
    succession::Ledger Led;
    const genfield::Field F = warm::warmField(R.ride);
    Led.seed = F.seed;
    Led.advance(8);
    succession::Grower Forward(F, Reg, Set, Led), Backward(F, Reg, Set, Led);
    std::vector<uint64_t> A(6), B(6);
    for (int64_t X = 0; X < 6; ++X)
        A[size_t(X)] = Forward.grow({X, 0}).digest();
    for (int64_t X = 5; X >= 0; --X)
        B[size_t(X)] = Backward.grow({X, 0}).digest();
    TestTrue(TEXT("opposite tile orders grow the same warm ride"), A == B);
    for (int64_t X = 0; X < 6; ++X)
        for (const succession::Tree& T : Forward.grow({X, 0}).trees)
        {
            const warm::WarmFamily* W = warm::warmFamily(Reg.families[T.family].name);
            if (W && W->tropical && succession::living(T.stage))
                TestTrue(TEXT("tropical forms only in wet warm ground"), R.ride->climate(T.x).rain >= 0.5 && R.ride->climate(T.x).warmth >= 0.45);
        }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWarmRegionsTestAdapter, "HorseGame.WarmRegions.CommandLineAndReplication",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWarmRegionsTestAdapter::RunTest(const FString& Parameters)
{
    // Catches: flags that do not reach the planet, or digests that never reach clients.
    const WarmRegionsArt::FStart Default = WarmRegionsArt::FromCommandLine(TEXT(""));
    TestEqual(TEXT("default seed"), int32(Default.Seed), 73);
    TestEqual(TEXT("default step"), Default.Step, 240);
    const WarmRegionsArt::FStart Set = WarmRegionsArt::FromCommandLine(TEXT("-WarmPlanetSeed=75 -WarmPlanetStep=10"));
    TestEqual(TEXT("seed flag"), int32(Set.Seed), 75);
    TestEqual(TEXT("a step before life is raised to the first living step"), Set.Step, 61);
    AWarmRegions::StaticClass()->SetUpRuntimeReplicationData();
    TArray<FLifetimeProperty> Props;
    GetDefault<AWarmRegions>()->GetLifetimeReplicatedProps(Props);
    for (const TCHAR* Name : {TEXT("ServerRide"), TEXT("ServerDigest"), TEXT("ServerLife")})
    {
        const FProperty* Property = FindFProperty<FProperty>(AWarmRegions::StaticClass(), Name);
        if (!TestNotNull(FString::Printf(TEXT("%s property"), Name), Property))
            continue;
        TestNotNull(FString::Printf(TEXT("%s replicates"), Name),
                    Props.FindByPredicate([&](const FLifetimeProperty& P) { return P.RepIndex == Property->RepIndex; }));
    }
    TestTrue(TEXT("The regions replicate"), GetDefault<AWarmRegions>()->GetIsReplicated());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWarmRegionsTestArt, "HorseGame.WarmRegions.ArtStaysOffPlacement",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWarmRegionsTestArt::RunTest(const FString& Parameters)
{
    // Catches: a tint that moves a tree, a rock, a split-rock half or a form, a tint that never
    // reaches the drawing, or a patch that draws nothing.
    const warm::PlanetRide& R = WarmRegionsTestRide();
    if (!R.ok())
        return false;
    const genfield::Field F = warm::warmField(R.ride);
    std::vector<warm::WarmPreset> Tinted = warm::warmPresets();
    for (warm::WarmPreset& P : Tinted)
        if (P.region == warm::Region::StoneDesert || P.region == warm::Region::Oasis || P.region == warm::Region::Rainforest)
            P.palette.leaf = 0xAA2222, P.palette.sand = 0x2222AA, P.palette.rock = 0x22AA22, P.recipe.tint = woods::Tint::Autumn;
    struct FGrown
    {
        succession::Registry Reg;
        std::vector<succession::PatchLife> Lives;
        std::vector<warm::PatchWarm> Plans;
    };
    auto Grow = [&](const std::vector<warm::WarmPreset>& Presets) {
        FGrown G;
        G.Reg = succession::stock();
        warm::registerWith(G.Reg, Presets);
        succession::Settings Set;
        warm::applyTo(Set, R.ride);
        succession::Ledger Ledger;
        Ledger.seed = F.seed;
        Ledger.advance(8);
        succession::Grower Grower(F, G.Reg, Set, Ledger);
        for (int64_t X = 0; X < F.layout.patchesX; ++X)
            G.Lives.push_back(Grower.grow({X, 0}));
        for (int64_t X = 0; X < F.layout.patchesX; ++X)
            G.Plans.push_back(warm::plan(F, *R.ride, {X, 0}, G.Lives, 8));
        return G;
    };
    const FGrown A = Grow(warm::warmPresets()), T = Grow(Tinted);
    bool bRecoloured = false;
    for (size_t I = 0; I < A.Plans.size(); ++I)
    {
        TestTrue(TEXT("the patch plans"), A.Plans[I].ok() && A.Lives[I].ok());
        TestTrue(TEXT("a tint moves no tree, log or rock"), A.Lives[I].solids == T.Lives[I].solids);
        TestTrue(TEXT("a tint moves no split-rock half"), A.Plans[I].solids == T.Plans[I].solids);
        TestTrue(TEXT("a tint moves no form"), A.Plans[I].forms == T.Plans[I].forms);
        const lowpoly::Shape SA = warm::art::patch(F, *R.ride, A.Plans[I], &A.Lives[I], A.Reg);
        const lowpoly::Shape ST = warm::art::patch(F, *R.ride, T.Plans[I], &T.Lives[I], T.Reg, Tinted);
        TestTrue(TEXT("every patch draws something"), !SA.empty());
        for (size_t K = 0; !bRecoloured && K < FMath::Min(SA.size(), ST.size()); ++K)
            bRecoloured = SA[K].colour.r != ST[K].colour.r || SA[K].colour.g != ST[K].colour.g || SA[K].colour.b != ST[K].colour.b;
    }
    TestTrue(TEXT("the tint does reach the drawing"), bRecoloured);
    return true;
}

#endif
