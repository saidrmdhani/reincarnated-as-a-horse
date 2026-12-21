#include "Features/BridgeSpan/BridgeSpanActor.h"
#include "Features/StreamFord/StreamFordActor.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
// The engine build runs the core of Tools/BridgeSpan/tests.cpp through the module that ships it,
// plus the adapter's own translation: transforms, names, packing, the command line and the prompt.

namespace
{
struct FBridgeSpanTestSite
{
    stream::Built Built;
    bridgespan::Located Found;
};

FBridgeSpanTestSite BridgeSpanTestSite(float Downstream = 320)
{
    genfield::Field Field;
    Field.layout.patchesX = 3, Field.layout.patchesY = 2;
    FBridgeSpanTestSite Out;
    Out.Built = stream::build(Field, StreamFordArt::DesignFor(Field, {}, nullptr));
    BridgeSpanArt::FRequest Request;
    Request.Downstream = Downstream;
    if (Out.Built.ok())
        Out.Found = bridgespan::locate(Out.Built.field, *Out.Built.ground, BridgeSpanArt::DesignFor(Request));
    else
        Out.Found.error = Out.Built.error;
    return Out;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBridgeSpanTestSiteFound, "HorseGame.BridgeSpan.SiteOnTheStream",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FBridgeSpanTestSiteFound::RunTest(const FString& Parameters)
{
    const FBridgeSpanTestSite T = BridgeSpanTestSite();
    if (!TestTrue(FString::Printf(TEXT("The site is found (%s)"), UTF8_TO_TCHAR(T.Found.error.c_str())), T.Found.ok()))
        return false;
    const bridgespan::Site& S = T.Found.site;
    TestTrue(TEXT("The deck clears the highest flood"), S.deckTop - S.deckThickness >= S.floodTop + 190);
    bridgespan::Ledger L(S);
    L.build(1, 1);
    const auto Physical = bridgespan::physical(T.Built.field, S, L.state());
    int32 Decks = 0, Abutments = 0;
    for (const bridgespan::Part& P : Physical)
    {
        Decks += P.kind == bridgespan::Kind::Deck ? 1 : 0;
        Abutments += P.kind == bridgespan::Kind::Abutment ? 1 : 0;
    }
    TestEqual(TEXT("One deck slab per bay"), Decks, int32(S.bays));
    TestEqual(TEXT("Two abutments"), Abutments, 2);
    TestFalse(TEXT("A site on the ford's trail is refused"), BridgeSpanTestSite(0).Found.ok());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBridgeSpanTestDuplicate, "HorseGame.BridgeSpan.DuplicateBuildRejected",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FBridgeSpanTestDuplicate::RunTest(const FString& Parameters)
{
    const FBridgeSpanTestSite T = BridgeSpanTestSite();
    if (!TestTrue(TEXT("Site"), T.Found.ok()))
        return false;
    bridgespan::Ledger L(T.Found.site);
    TestTrue(TEXT("The first build is accepted"), L.build(1, 1) == bridgespan::Verdict::Accepted);
    TestTrue(TEXT("A second build is a duplicate"), L.build(1, 2) == bridgespan::Verdict::Duplicate);
    TestTrue(TEXT("A test event destroys the span"), L.damage(2, bridgespan::Cause::Test) == bridgespan::Verdict::Accepted);
    TestTrue(TEXT("Damage to a missing span is refused"), L.damage(3, bridgespan::Cause::Flood) == bridgespan::Verdict::NothingToDamage);
    TestTrue(TEXT("A repair is accepted"), L.build(4, 2) == bridgespan::Verdict::Accepted);
    TestEqual(TEXT("Three events"), int32(L.history().size()), 3);
    TestTrue(TEXT("Rebuilt"), L.state().phase == bridgespan::Phase::Rebuilt);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBridgeSpanTestSaved, "HorseGame.BridgeSpan.SavedHistoryRoundTrips",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FBridgeSpanTestSaved::RunTest(const FString& Parameters)
{
    const FBridgeSpanTestSite T = BridgeSpanTestSite();
    if (!TestTrue(TEXT("Site"), T.Found.ok()))
        return false;
    bridgespan::Ledger L(T.Found.site);
    L.build(5, 1);
    L.damage(9, bridgespan::Cause::Test);
    const std::string Text = bridgespan::save(L, 73);
    // Through Unreal's strings, as the adapter saves and loads it.
    const FString Stored(UTF8_TO_TCHAR(Text.c_str()));
    std::string Why;
    const std::optional<bridgespan::Ledger> Back = bridgespan::load(TCHAR_TO_UTF8(*Stored), T.Found.site, 73, &Why);
    if (!TestTrue(FString::Printf(TEXT("The saved history loads (%s)"), UTF8_TO_TCHAR(Why.c_str())), Back.has_value()))
        return false;
    TestTrue(TEXT("The same ledger after a restart"), Back->digest() == L.digest() && Back->state() == L.state());
    TestFalse(TEXT("A truncated file is refused"), bridgespan::load(Text.substr(0, Text.size() / 2), T.Found.site, 73).has_value());
    TestFalse(TEXT("A file for another seed is refused"), bridgespan::load(Text, T.Found.site, 74).has_value());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBridgeSpanTestAdapter, "HorseGame.BridgeSpan.AdapterTranslation",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FBridgeSpanTestAdapter::RunTest(const FString& Parameters)
{
    const FBridgeSpanTestSite T = BridgeSpanTestSite();
    if (!TestTrue(TEXT("Site"), T.Found.ok()))
        return false;
    const bridgespan::Site& S = T.Found.site;
    // The site replicates as int64s and comes back whole.
    const TArray<int64> Packed = BridgeSpanArt::PackSite(S);
    std::vector<int64_t> Values;
    for (const int64 V : Packed)
        Values.push_back(int64_t(V));
    const std::optional<bridgespan::Site> Back = bridgespan::unpack(Values.data(), Values.size());
    TestTrue(TEXT("The packed site unpacks to the same site"), Back.has_value() && *Back == S);
    // Each abutment box, as the component transform places it, has its top meet the deck at the seat.
    bridgespan::Ledger L(S);
    L.build(1, 1);
    const auto F = bridgespan::detail::frame(S);
    TSet<FName> Names;
    for (const bridgespan::Part& P : bridgespan::physical(T.Built.field, S, L.state()))
    {
        Names.Add(BridgeSpanArt::PartName(P));
        if (P.kind != bridgespan::Kind::Abutment)
            continue;
        const FTransform X = BridgeSpanArt::ToTransform(P.box);
        // The seat end of the top face: towards the deck along local X.
        const double Towards = P.index == 1 ? -1 : 1;
        const FVector Seat = X.TransformPosition(FVector(Towards * P.box.hx, 0, P.box.hz));
        TestTrue(TEXT("The abutment's top meets the deck at its seat"),
                 FMath::Abs(Seat.Z - bridgespan::detail::cm(S.deckTop)) < 0.1 &&
                     FMath::Abs(FMath::Abs(F.along(Seat.X, Seat.Y)) - bridgespan::detail::cm(S.halfSpan)) < 0.1);
    }
    TestEqual(TEXT("Every physical part has its own component name"), Names.Num(), int32(2 + 3 * S.bays));
    TestTrue(TEXT("Names are stable"), BridgeSpanArt::PartName(bridgespan::physical(T.Built.field, S, L.state())[0]) ==
                                           BridgeSpanArt::PartName(bridgespan::physical(T.Built.field, S, L.state())[0]));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBridgeSpanTestCommandLine, "HorseGame.BridgeSpan.CommandLineAndPrompt",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FBridgeSpanTestCommandLine::RunTest(const FString& Parameters)
{
    const BridgeSpanArt::FRequest R =
        BridgeSpanArt::FromCommandLine(TEXT("-BridgeSpanDownstream=340 -BridgeSpanTestEvents -BridgeSpanNoSave -BridgeSpanStorms=4 -BridgeSpanLook=3"));
    TestEqual(TEXT("Downstream"), R.Downstream, 340.f);
    TestTrue(TEXT("Test events"), R.bTestEvents);
    TestTrue(TEXT("No save"), R.bNoSave);
    TestEqual(TEXT("Storm chance clamps to 1"), R.StormChance, 1.f);
    TestEqual(TEXT("Look"), R.Look, uint32(3));
    const BridgeSpanArt::FRequest Plain = BridgeSpanArt::FromCommandLine(TEXT("-PastureFeatures=BridgeSpan"));
    TestFalse(TEXT("Test events are off by default"), Plain.bTestEvents);
    TestTrue(TEXT("Build prompt on an unbuilt site"), BridgeSpanArt::PromptFor(bridgespan::Phase::Unbuilt).Contains(TEXT("build")));
    TestTrue(TEXT("Repair prompt on a missing span"), BridgeSpanArt::PromptFor(bridgespan::Phase::Missing).Contains(TEXT("repair")));
    TestTrue(TEXT("No prompt while the span stands"), BridgeSpanArt::PromptFor(bridgespan::Phase::Intact).IsEmpty());
    return true;
}
#endif
