#include "Features/AlpinePass/AlpinePassActor.h"
#include "Features/Succession/SuccessionActor.h"
#include "Features/MeadowVista/Vista.h"
#include "Misc/AutomationTest.h"
#include "Net/UnrealNetwork.h"

#include <array>

namespace
{
const alpine::Transect& AlpineTestTransect()
{
    static const alpine::Transect T = [] {
        const planetground::Snapshot Snap = planetground::simulate(73, 4, 240);
        const alpine::Site Site = alpine::passSite(*Snap.world);
        return alpine::planetTransect(*Snap.world, Site.low, Site.high, 320);
    }();
    return T;
}
} // namespace

// Bug: the engine's compiler builds a different pass from the offline tools, or water leaks.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAlpinePassTestCore, "HorseGame.AlpinePass.ThawConservesWaterAndExposesCracks",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FAlpinePassTestCore::RunTest(const FString& Parameters)
{
    const alpine::Transect& T = AlpineTestTransect();
    TestTrue(TEXT("seed 73 has a transect"), T.ok() && T.steps() == 320);
    const alpine::Pass Now(T, {});
    alpine::Ledger Thaw;
    Thaw.events.push_back({alpine::Spell::Thaw, 40, 6});
    const alpine::Pass After(T, Thaw);
    TestTrue(TEXT("both passes build"), Now.ok() && After.ok());
    for (const alpine::Pass* P : {&Now, &After})
    {
        const alpine::Water& W = P->ice().water;
        TestTrue(TEXT("water balances"), FMath::Abs(W.residual()) < 1e-9 * (W.initial + W.input));
    }
    int32 Before = 0, Later = 0;
    for (const alpine::Crevasse& C : Now.crevasses())
        Before += C.exposed;
    for (const alpine::Crevasse& C : After.crevasses())
        Later += C.exposed;
    TestTrue(FString::Printf(TEXT("a thaw exposes crevasses (%d -> %d)"), Before, Later), Later > Before);
    TestTrue(TEXT("the snowline rises"), After.ice().snowline > Now.ice().snowline);
    TestTrue(TEXT("a rebuild agrees"), alpine::Pass(T, Thaw).digest() == After.digest());
    return true;
}

// Bug: the track has a ledge or a seam cracks in the engine build.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAlpinePassTestTrack, "HorseGame.AlpinePass.TrackHasNoLedgeAndSeamsClose",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FAlpinePassTestTrack::RunTest(const FString& Parameters)
{
    const alpine::Pass P(AlpineTestTransect(), {});
    const alpine::Layout& L = P.layout();
    TArray<alpine::Tile> Tiles;
    for (int32 I = 0; I < int32(L.cells.size()); ++I)
        Tiles.Add(alpine::buildTile(P, I));
    double Worst = 0;
    const auto& R = P.route();
    for (size_t I = 0; I + 1 < R.size(); ++I)
    {
        const double Len = FMath::Sqrt(FMath::Square(R[I + 1].x - R[I].x) + FMath::Square(R[I + 1].y - R[I].y));
        double Prev = TNumericLimits<double>::Lowest();
        for (double D = 0; D <= Len; D += 10)
        {
            const double X = R[I].x + (R[I + 1].x - R[I].x) * D / Len, Y = R[I].y + (R[I + 1].y - R[I].y) * D / Len;
            if (!P.inside(X - 30, Y - 30) || !P.inside(X + 30, Y + 30))
                continue;
            const int32 T = FMath::Clamp(int32((X - L.originX) / L.tile), 0, Tiles.Num() - 1);
            const double Z = alpine::meshZ(Tiles[T], X, Y);
            if (Prev > TNumericLimits<double>::Lowest())
                Worst = FMath::Max(Worst, FMath::Abs(Z - Prev));
            Prev = Z;
        }
    }
    TestTrue(FString::Printf(TEXT("no 10 cm move on the track rises more than 8 cm (%.2f)"), Worst), Worst < 8);
    for (int32 I = 0; I + 1 < Tiles.Num(); ++I)
    {
        double Gap = 0;
        for (double Y = L.originY; Y <= L.originY + L.width; Y += 25)
            Gap = FMath::Max(Gap, FMath::Abs(alpine::meshZ(Tiles[I], Tiles[I].x1, Y) - alpine::meshZ(Tiles[I + 1], Tiles[I].x1, Y)));
        TestTrue(FString::Printf(TEXT("tile %d meets tile %d (%.3g)"), I, I + 1, Gap), Gap < 1e-6);
    }
    return true;
}

// Bug: a spell or digest does not replicate, so late joiners build an older pass.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAlpinePassTestReplication, "HorseGame.AlpinePass.LedgerReplicates",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FAlpinePassTestReplication::RunTest(const FString& Parameters)
{
    AAlpinePass::StaticClass()->SetUpRuntimeReplicationData();
    TArray<FLifetimeProperty> Props;
    GetDefault<AAlpinePass>()->GetLifetimeReplicatedProps(Props);
    TSet<FName> Names;
    for (const FLifetimeProperty& P : Props)
        if (const FProperty* Prop = AAlpinePass::StaticClass()->ClassReps.IsValidIndex(P.RepIndex) ? AAlpinePass::StaticClass()->ClassReps[P.RepIndex].Property : nullptr)
            Names.Add(Prop->GetFName());
    for (const TCHAR* Name : {TEXT("Seed"), TEXT("Step"), TEXT("LowCell"), TEXT("HighCell"), TEXT("Spells"), TEXT("ServerLedger"), TEXT("ServerDigest"),
                              TEXT("ServerDigestLedger"), TEXT("Refusals")})
        TestTrue(FString::Printf(TEXT("%s replicates"), Name), Names.Contains(FName(Name)));
    UAlpinePassRider::StaticClass()->SetUpRuntimeReplicationData();
    TestTrue(TEXT("the rider component replicates for its server RPC"), GetDefault<UAlpinePassRider>()->GetIsReplicated());
    return true;
}

// Bug: the server accepts a spell that breaks the ledger.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAlpinePassTestRefusals, "HorseGame.AlpinePass.RefusesBadSpells",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FAlpinePassTestRefusals::RunTest(const FString& Parameters)
{
    alpine::Ledger L;
    TestTrue(TEXT("a thaw is accepted"), alpine::refuse(L, {alpine::Spell::Thaw, 40, 6}).empty());
    TestFalse(TEXT("a long spell is refused"), alpine::refuse(L, {alpine::Spell::Thaw, 400, 6}).empty());
    TestFalse(TEXT("a huge change is refused"), alpine::refuse(L, {alpine::Spell::Advance, 10, 40}).empty());
    TestFalse(TEXT("an unknown spell is refused"), alpine::refuse(L, {alpine::Spell(7), 10, 4}).empty());
    const AlpinePassArt::FStart S = AlpinePassArt::FromCommandLine(TEXT("-PlanetSeed=74 -PlanetStep=5 -AlpineHistory=99999"));
    TestTrue(TEXT("flags are read and clamped"), S.Seed == 74 && S.Step == 61 && S.History == 4000);
    return true;
}

// Bug: the alpine families are missing from Succession's registry, or break its validation.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAlpinePassTestRegistry, "HorseGame.AlpinePass.RegistersWithSuccession",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FAlpinePassTestRegistry::RunTest(const FString& Parameters)
{
    succession::Registry R = succession::stock();
    alpine::registerWith(R);
    TestTrue(TEXT("the registry validates"), R.validate().empty());
    TestTrue(TEXT("Krummholz, BorealSpruce and DwarfBirch are families"), R.family("Krummholz") >= 0 && R.family("BorealSpruce") >= 0 && R.family("DwarfBirch") >= 0);
    TestTrue(TEXT("the four alpine biomes are registered"), R.biomeIndex("BorealForest") >= 0 && R.biomeIndex("HighMeadow") >= 0 && R.biomeIndex("Tundra") >= 0 &&
                                                               R.biomeIndex("IceCap") >= 0);
    const succession::Registry Pass = alpine::passRegistry(succession::stock());
    TestTrue(TEXT("the pass classifies the alpine biomes first"), Pass.biomes.size() > 4 && Pass.biomes[0].name == "IceCap");
    TestTrue(TEXT("the fallback stays last"), Pass.biomes.back().name == succession::stock().biomes.back().name);
    return true;
}

// Bug: the backdrop hook changes the default peaks, or ignores the pass's snowline.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAlpinePassTestBackdrop, "HorseGame.AlpinePass.BackdropTakesTheSnowline",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FAlpinePassTestBackdrop::RunTest(const FString& Parameters)
{
    const std::vector<vista::Tri> Plain = vista::backdrop(69, 230);
    // The hook still draws each peak's random line, so every peak keeps its place: each peak the
    // callback is asked about is an apex of the plain backdrop.
    std::vector<std::array<double, 3>> Asked;
    vista::backdrop(69, 230, [&Asked](double X, double Y, double H) { Asked.push_back({X, Y, H}); return 0.5; });
    int32 Found = 0;
    for (const std::array<double, 3>& A : Asked)
    {
        bool bApex = false;
        for (const vista::Tri& T : Plain)
            for (int K = 0; K < 3 && !bApex; ++K)
                bApex = T.p[K][0] == A[0] && T.p[K][1] == A[1] && T.p[K][2] == A[2];
        Found += bApex;
    }
    TestTrue(FString::Printf(TEXT("the hook keeps every peak in place (%d of %d)"), Found, int32(Asked.size())), Asked.size() >= 3 && Found == int32(Asked.size()));
    auto LowestSnow = [](const std::vector<vista::Tri>& Tris) {
        double Low = 1e18;
        for (const vista::Tri& T : Tris)
            if (T.colour.r > 230 && T.colour.b > 240)
                for (int K = 0; K < 3; ++K)
                    Low = FMath::Min(Low, T.p[K][2]);
        return Low;
    };
    const double High = AlpinePassArt::BackdropSnowLine(0.9), Low = AlpinePassArt::BackdropSnowLine(0.1);
    const std::vector<vista::Tri> Thawed = vista::backdrop(69, 230, [High](double, double, double) { return High; });
    const std::vector<vista::Tri> Snowy = vista::backdrop(69, 230, [Low](double, double, double) { return Low; });
    TestTrue(TEXT("the line keeps the triangle count"), Thawed.size() == Plain.size());
    TestTrue(FString::Printf(TEXT("a higher pass snowline lifts the caps (%.0f vs %.0f)"), LowestSnow(Thawed), LowestSnow(Snowy)), LowestSnow(Thawed) > LowestSnow(Snowy) + 300);
    return true;
}
