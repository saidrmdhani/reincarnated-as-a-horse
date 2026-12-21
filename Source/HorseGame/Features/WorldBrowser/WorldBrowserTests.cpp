#include "Features/WorldBrowser/WorldBrowserActor.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"

#if WITH_DEV_AUTOMATION_TESTS

// Server flags. Catches: a bad depth reaching the simulation, a save name escaping Saved/, and
// clients reading generation settings from their own command line (FromCommandLine is server-only).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWorldBrowserCommandLineTest, "HorseGame.WorldBrowser.CommandLine",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWorldBrowserCommandLineTest::RunTest(const FString&)
{
    const WorldBrowserArt::FServerConfig Default = WorldBrowserArt::FromCommandLine(TEXT(""));
    TestTrue(TEXT("defaults"), Default.Settings == worldbrowser::Settings{} && !Default.bPersist && Default.BudgetMs == 0);
    const WorldBrowserArt::FServerConfig Set =
        WorldBrowserArt::FromCommandLine(TEXT("-PlanetSeed=75 -PlanetDepth=3 -PlanetStep=300 -WorldBrowserBudgetMs=40 -WorldBrowserPersist -WorldBrowserSave=../../evil"));
    TestTrue(TEXT("settings"), Set.Settings == worldbrowser::Settings{75, 3, 300});
    TestEqual(TEXT("budget"), Set.BudgetMs, 40.0);
    TestTrue(TEXT("persist"), Set.bPersist);
    TestEqual(TEXT("save name is a plain file in Saved/WorldBrowser"), FPaths::GetCleanFilename(Set.SavePath), FString(TEXT("______evil.txt")));
    TestTrue(TEXT("save folder"), FPaths::GetPath(Set.SavePath).EndsWith(TEXT("WorldBrowser")));
    // Clamped exactly as GlobeEntry clamps, so the browser and the ground never differ.
    TestTrue(TEXT("depth and step clamp like GlobeEntry"),
             WorldBrowserArt::FromCommandLine(TEXT("-PlanetSeed=80 -PlanetDepth=9 -PlanetStep=3000")).Settings == worldbrowser::Settings{80, 5, 2000});
    return true;
}

// Replication. Catches: a missing DOREPLIFETIME that leaves late joiners on the old generation,
// without the digest, or without the save and pause state.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWorldBrowserReplicationTest, "HorseGame.WorldBrowser.Replication",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWorldBrowserReplicationTest::RunTest(const FString&)
{
    AWorldBrowserState::StaticClass()->SetUpRuntimeReplicationData();
    TArray<FLifetimeProperty> Props;
    GetDefault<AWorldBrowserState>()->GetLifetimeReplicatedProps(Props);
    TSet<FName> Names;
    for (const FLifetimeProperty& P : Props)
        if (const FProperty* Prop = AWorldBrowserState::StaticClass()->ClassReps[P.RepIndex].Property)
            Names.Add(Prop->GetFName());
    for (const TCHAR* Name : {TEXT("Seed"), TEXT("Depth"), TEXT("Target"), TEXT("Generation"), TEXT("CompletedStep"), TEXT("bPaused"),
                              TEXT("bBudgetStop"), TEXT("DigestStep"), TEXT("Digest"), TEXT("Status"), TEXT("SaveStatus"), TEXT("bGroundDepends")})
        TestTrue(FString::Printf(TEXT("%s replicates"), Name), Names.Contains(FName(Name)));
    TestTrue(TEXT("always relevant"), GetDefault<AWorldBrowserState>()->bAlwaysRelevant);
    return true;
}

// Authority through the actor. Catches: a guest's refusal hiding behind an unrelated reason, and a
// host replacing the world under riders. (WorldBrowserProbe checks the settings stay unchanged.)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWorldBrowserAuthorityTest, "HorseGame.WorldBrowser.Authority",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWorldBrowserAuthorityTest::RunTest(const FString&)
{
    AWorldBrowserState* State = NewObject<AWorldBrowserState>();
    WorldBrowserArt::FServerConfig Config;
    State->Configure(Config, true);
    for (worldbrowser::Request R : {worldbrowser::Request::Pause, worldbrowser::Request::Resume, worldbrowser::Request::NewWorld})
        TestTrue(TEXT("guest refused with the reason"), State->HandleRequest(false, R, {74, 4, 240}).Contains(TEXT("ONLY THE HOST")));
    TestTrue(TEXT("host may not swap the world under riders"),
             State->HandleRequest(true, worldbrowser::Request::NewWorld, {74, 4, 240}).Contains(TEXT("RESTART THE SERVER")));
    return true;
}

// The core under the engine's compiler settings. Catches: floating-point differences that move the
// seed-73 quake (step 875, cell 1496) and so the stale-region check, and a resume that differs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWorldBrowserCoreTest, "HorseGame.WorldBrowser.Core",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWorldBrowserCoreTest::RunTest(const FString&)
{
    worldbrowser::Session S({73, 4, 875});
    S.advance(874);
    const worldbrowser::RegionRef Ref = worldbrowser::selectReach(S.world(), 73, 4, 384);
    TestTrue(TEXT("fresh region"), Ref.valid() && worldbrowser::checkRegion(Ref, S.world(), 73, 4).empty());
    S.advance(1);
    const FString Stale = UTF8_TO_TCHAR(worldbrowser::checkRegion(Ref, S.world(), 73, 4).c_str());
    TestTrue(FString::Printf(TEXT("quake makes it stale: %s"), *Stale), Stale.Contains(TEXT("STALE REGION")) && Stale.Contains(TEXT("1496")));

    const worldbrowser::Settings Small{73, 3, 90};
    worldbrowser::Session Whole(Small), Part(Small);
    Whole.advance(1000);
    Part.advance(33);
    const worldbrowser::Saved Saved = worldbrowser::readSave(worldbrowser::saveText(Part), Small);
    worldbrowser::Session Resumed(Small);
    Resumed.resume(Saved);
    Resumed.advance(1000);
    TestTrue(TEXT("resume matches an uninterrupted run"), Saved.ok() && Resumed.error().empty() && Resumed.digest() == Whole.digest());
    TestTrue(TEXT("other seed refused"), !worldbrowser::readSave(worldbrowser::saveText(Part), {74, 3, 90}).ok());
    // Technical layers hidden by default; the high-contrast palette meets 7:1.
    for (const auto* L : worldbrowser::Layers::defaults().visible(false))
        TestFalse(TEXT("technical layer hidden"), L->technical());
    const worldbrowser::Palette High = worldbrowser::paletteFor(true);
    TestTrue(TEXT("high contrast"), worldbrowser::contrast(High.text, High.panel) >= 7);
    return true;
}

#endif
