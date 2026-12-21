#include "Features/Upheaval/UpheavalActor.h"
#include "Features/Watercourse/WatercourseActor.h"
#include "Misc/AutomationTest.h"
#include "Net/UnrealNetwork.h"

#if WITH_DEV_AUTOMATION_TESTS
// The engine build runs the key acceptance checks from Tools/Upheaval/tests.cpp through the module that
// ships them, plus the adapter's own translation and replication. Each names the bug it catches.

namespace
{
genfield::Field UpheavalTestField(int32 X = 4, int32 Y = 4)
{
    genfield::Field F;
    F.seed = 73;
    F.layout.patchesX = X, F.layout.patchesY = Y;
    return F;
}

// The authored watercourse carved into a 4 x 4 field, with the showcase over it.
struct FUpheavalTestScene
{
    genfield::Field Field;
    std::shared_ptr<const course::Ground> Network;
    upheaval::Log Log;
    bool bOk = false;

    FUpheavalTestScene()
    {
        Field = UpheavalTestField();
        const course::Built Built = course::build(Field, course::authored());
        bOk = Built.ok();
        if (!bOk)
            return;
        Network = Built.ground;
        Field.ground = Built.ground;
        Log.events = upheaval::showcase(Field.layout, Network.get());
    }

    std::shared_ptr<const upheaval::Terrain> At(int32 Count) const
    {
        return upheaval::build(Field, Network.get(), upheaval::authoredSite(), Log, Count);
    }
};

} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUpheavalNetEntryTest, "HorseGame.Upheaval.EventsCrossTheNetworkIntact",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUpheavalNetEntryTest::RunTest(const FString& Parameters)
{
    // Catches a replicated field narrower than the event's (a clipped salt or a negative heading lost),
    // which would build different land on clients.
    upheaval::Log Log;
    Log.events = upheaval::showcase(UpheavalTestField(3, 2).layout, nullptr);
    upheaval::Event Odd;
    Odd.kind = upheaval::Kind::LavaFlow, Odd.step = 90, Odd.cue = 7, Odd.x = -12345, Odd.y = 67890, Odd.heading = -170, Odd.size = 1500;
    Odd.magnitude = 600, Odd.flags = upheaval::kRedirect | upheaval::kUseHeading, Odd.salt = 0xFFFFFFF0u;
    Log.events.push_back(Odd);
    upheaval::Log Back;
    for (const upheaval::Event& E : Log.events)
        Back.events.push_back(FUpheavalEventEntry::From(E).ToEvent());
    TestEqual(TEXT("Every event survives its UPROPERTY form"), upheaval::digest(Back), upheaval::digest(Log));
    FUpheavalEventEntry Bad = FUpheavalEventEntry::From(Odd);
    Bad.Kind = 200;
    TestTrue(TEXT("An unknown kind arriving from the network becomes a known one"), int32(Bad.ToEvent().kind) < upheaval::kKinds);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUpheavalRequestTest, "HorseGame.Upheaval.CommandLine",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUpheavalRequestTest::RunTest(const FString& Parameters)
{
    const UpheavalArt::FRequest Plain = UpheavalArt::FromCommandLine(TEXT("-PastureFeatures=GenerationField,Upheaval"));
    TestEqual(TEXT("The showcase by default"), Plain.Script, FString(TEXT("Showcase")));
    TestFalse(TEXT("No journal unless asked"), Plain.bPersist);
    // Catches a probe run that plays the showcase, whose events miss the rider it should rescue.
    const UpheavalArt::FRequest Probe = UpheavalArt::FromCommandLine(TEXT("-PastureFeatures=GenerationField,Upheaval,UpheavalProbe"));
    TestEqual(TEXT("The probe drills"), Probe.Script, FString(TEXT("Drill")));
    TestEqual(TEXT("Two steps a second for the probe"), Probe.Rate, 0.5f);
    const UpheavalArt::FRequest Asked = UpheavalArt::FromCommandLine(
        TEXT("-PastureFeatures=GenerationField,Upheaval,UpheavalProbe -UpheavalScript=Showcase -UpheavalRate=0.25 -UpheavalStart=9 -UpheavalPersist"));
    TestEqual(TEXT("An explicit script wins over the probe's"), Asked.Script, FString(TEXT("Showcase")));
    TestEqual(TEXT("Rate"), Asked.Rate, 0.25f);
    TestEqual(TEXT("Start"), Asked.Start, 9);
    TestTrue(TEXT("Persist"), Asked.bPersist);
    const UpheavalArt::FRequest Wild = UpheavalArt::FromCommandLine(TEXT("-PastureFeatures=Upheaval -UpheavalRate=-3 -UpheavalStart=-50"));
    TestEqual(TEXT("A negative rate holds the clock"), Wild.Rate, 0.f);
    TestEqual(TEXT("A negative start clamps to 0"), Wild.Start, 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUpheavalReplicationTest, "HorseGame.Upheaval.LogAndRescuesReplicate",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUpheavalReplicationTest::RunTest(const FString& Parameters)
{
    // Catches a log, clock or rescue that never reaches clients (a late joiner would build bare land, a
    // watcher would never see the rescue).
    auto Conditions = [this](UClass* Class, const UObject* Default, std::initializer_list<const TCHAR*> Names) {
        Class->SetUpRuntimeReplicationData();
        TArray<FLifetimeProperty> Props;
        Default->GetLifetimeReplicatedProps(Props);
        for (const TCHAR* Name : Names)
        {
            const FProperty* Property = FindFProperty<FProperty>(Class, Name);
            const FLifetimeProperty* Found = Property ? Props.FindByPredicate([&](const FLifetimeProperty& P) { return P.RepIndex == Property->RepIndex; }) : nullptr;
            TestTrue(FString::Printf(TEXT("%s.%s replicates on every change"), *Class->GetName(), Name), Found && Found->Condition == COND_None);
        }
    };
    Conditions(AUpheavalLog::StaticClass(), GetDefault<AUpheavalLog>(), {TEXT("Events"), TEXT("Clock"), TEXT("Rate")});
    Conditions(UUpheavalRescue::StaticClass(), GetDefault<UUpheavalRescue>(), {TEXT("Rescues"), TEXT("LastRefuge"), TEXT("LastEvent")});
    TestTrue(TEXT("The log is relevant everywhere"), GetDefault<AUpheavalLog>()->bAlwaysRelevant);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUpheavalSolidsTest, "HorseGame.Upheaval.SolidsStandOnTheGround",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUpheavalSolidsTest::RunTest(const FString& Parameters)
{
    const genfield::Field Plain = UpheavalTestField(3, 2);
    const upheaval::Log Log{upheaval::showcase(Plain.layout, nullptr)};
    const auto Terrain = upheaval::build(Plain, nullptr, upheaval::authoredSite(), Log, int32(Log.events.size()));
    int32 Solids = 0, Floating = 0, Tiny = 0;
    TSet<uint64> Ids;
    for (const upheaval::Prop& P : Terrain->solidsAndProps())
    {
        if (!P.solid)
            continue;
        ++Solids;
        FVector Extent;
        const FTransform At = UpheavalArt::SolidTransform(P, Extent);
        // Catches a collision box hovering over or buried under its prop.
        Floating += FMath::Abs(At.GetLocation().Z - Extent.Z - P.z) > 1;
        // A box thinner than a hoof lets a horse walk through what it sees.
        Tiny += Extent.X < 10 || Extent.Y < 10 || Extent.Z * 2 < 30;
        Ids.Add(P.id);
    }
    TestTrue(TEXT("The showcase leaves solid props"), Solids >= 8);
    TestEqual(TEXT("Every solid box sits on its prop's ground"), Floating, 0);
    TestEqual(TEXT("No solid box is too thin to stop a horse"), Tiny, 0);
    // Catches two solids sharing a deterministic name, which breaks net addressing.
    TestEqual(TEXT("Every solid has its own id"), Ids.Num(), Solids);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUpheavalColourTest, "HorseGame.Upheaval.LavaCoolsToBasalt",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUpheavalColourTest::RunTest(const FString& Parameters)
{
    const FColor Hot = UpheavalArt::ColourOf(upheaval::Material::Crust, 1, 1);
    const FColor Cold = UpheavalArt::ColourOf(upheaval::Material::Crust, 0, 1);
    const FColor Basalt = UpheavalArt::ColourOf(upheaval::Material::Basalt, 0, 1);
    // Catches lava that never cools, or cools to something other than the basalt around it.
    TestTrue(TEXT("Fresh lava glows orange"), Hot.R > Hot.G && Hot.G > Hot.B && Hot.R > 200);
    TestEqual(TEXT("Cold crust is basalt"), Cold, Basalt);
    TestTrue(TEXT("Runout snow is lighter than the scarp rock"),
             UpheavalArt::ColourOf(upheaval::Material::Runout, 0, 1).G > UpheavalArt::ColourOf(upheaval::Material::Scarp, 0, 1).G);
    // Pine Valley's paint uses alpha for glow: the ground must not glow.
    TestEqual(TEXT("No glow in the paint's alpha"), int32(Hot.A), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUpheavalShowcaseTest, "HorseGame.Upheaval.IslandClosedReachColdJoinAndReload",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUpheavalShowcaseTest::RunTest(const FString& Parameters)
{
    const FUpheavalTestScene S;
    if (!TestTrue(TEXT("The watercourse builds on 4 x 4"), S.bOk))
        return false;
    const int32 N = int32(S.Log.events.size());
    const auto All = S.At(N);
    // A new island where the lake was.
    const upheaval::Imprint* Island = nullptr;
    for (const upheaval::Imprint& M : All->imprints())
        Island = !Island && M.island ? &M : Island;
    // Its crater may hold water; its rim must stand clear of the lake.
    const double RimX = Island ? Island->cx + Island->crater * 1.1 : 0, RimY = Island ? Island->cy : 0;
    TestTrue(TEXT("An uplift raises an island in the lake"), Island && !All->wetAt(RimX, RimY) && All->surface(RimX, RimY) > Island->water + 15);
    // Catches a dam that is only terrain: the watercourse must run dry past it.
    const int32 Rill = S.Network->rillReach();
    TestTrue(TEXT("A slide closes or redirects the rill"), All->reachState(Rill) != 0);
    course::Flow Flow = S.Network->flowOf(S.Network->replay(course::Season::Cycle, 30));
    All->filter(Flow);
    int32 Wet = 0, Dry = 0;
    for (const upheaval::Imprint& M : All->imprints())
        if (M.dam.found)
            for (size_t K = M.dam.dry0; K <= M.dam.dry1; ++K)
                ++Dry, Wet += Flow.level[size_t(M.dam.reach)][K] > S.Network->reaches()[size_t(M.dam.reach)].bed[K] + 1e-6;
    TestTrue(TEXT("The dammed stretch runs dry in the watercourse's flow"), Dry > 0 && Wet == 0);
    // Cold join: the same land, no explosion replayed.
    upheaval::Witness Cold;
    TestTrue(TEXT("A cold join witnesses nothing"), upheaval::witness(Cold, N).empty());
    const auto Joined = S.At(N);
    TestEqual(TEXT("A joiner builds the same props"), upheaval::propDigest(*Joined), upheaval::propDigest(*All));
    // Reload: the journal rebuilds the same affected tiles.
    upheaval::Log Back;
    int Step = 0;
    std::string Error;
    TestTrue(TEXT("The journal reloads"), upheaval::load(upheaval::save(S.Log, 99), S.Field.layout, Back, Step, Error));
    const auto Reloaded = upheaval::build(S.Field, S.Network.get(), upheaval::authoredSite(), Back, upheaval::appliedCount(Back, Step));
    const auto Before = upheaval::tileDigests(upheaval::wrap(S.Field, All), *All);
    const auto After = upheaval::tileDigests(upheaval::wrap(S.Field, Reloaded), *Reloaded);
    TestTrue(TEXT("Every affected tile matches after reload"), !Before.empty() && Before == After);
    TestTrue(TEXT("The events touch some tiles, not all"), int32(Before.size()) < S.Field.layout.patchesX * S.Field.layout.patchesY);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUpheavalDrillTest, "HorseGame.Upheaval.DrillRescuesTheStandPointOnly",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUpheavalDrillTest::RunTest(const FString& Parameters)
{
    // The probe's scene: catches a drill whose slide misses the stand point, whose refuge is cut off, or
    // whose watcher would be taken too.
    const genfield::Field F = UpheavalTestField(2, 1);
    const upheaval::Log Log{upheaval::drill(F.layout, 40)};
    const auto One = upheaval::build(F, nullptr, upheaval::authoredSite(), Log, 1);
    const auto Both = upheaval::build(F, nullptr, upheaval::authoredSite(), Log, 2);
    const upheaval::P2 Stand = upheaval::standPoint(F.layout), Watch = upheaval::watchPoint(F.layout);
    const upheaval::Travel T1 = One->travel(), T2 = Both->travel();
    TestTrue(TEXT("The slide takes the rider on the stand point"), One->rescues(0, Stand.x, Stand.y, T1));
    bool bFound = false;
    const upheaval::P2 R = One->refuge(0, T1, &bFound);
    TestTrue(TEXT("Its refuge is on the field and reachable"), bFound && T1.reachable(R.x, R.y) && !One->hazard(0, R.x, R.y));
    TestFalse(TEXT("The watcher is left alone by the slide"), One->rescues(0, Watch.x, Watch.y, T1));
    TestFalse(TEXT("And by the quake"), Both->rescues(1, Watch.x, Watch.y, T2));
    TestTrue(TEXT("The watcher can always ride out"), T2.reachable(Watch.x, Watch.y));
    return true;
}

#endif
