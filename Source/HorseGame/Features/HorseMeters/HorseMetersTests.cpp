#include "Features/HorseMeters/HorseMeters.h"
#include "Misc/AutomationTest.h"
#include "Net/UnrealNetwork.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHorseMetersRulesTest, "HorseGame.HorseMeters.Rules",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FHorseMetersRulesTest::RunTest(const FString& Parameters)
{
    using namespace horsemeters;
    TestEqual(TEXT("Health starts full"), startLevel(Meter::Health), 100);
    TestEqual(TEXT("Happiness starts content"), startLevel(Meter::Happiness), 75);
    TestTrue(TEXT("Starting levels are inside the range"),
             clampLevel(kStartHealth) == kStartHealth && clampLevel(kStartHappiness) == kStartHappiness);
    TestEqual(TEXT("Clamped above"), clampLevel(140), 100);
    TestEqual(TEXT("Clamped below"), clampLevel(-3), 0);
    TestEqual(TEXT("Kept inside"), clampLevel(42), 42);
    TestEqual(TEXT("Health label"), FString(ANSI_TO_TCHAR(horsemeters::label(Meter::Health))), FString(TEXT("HEALTH")));
    TestEqual(TEXT("Happiness label"), FString(ANSI_TO_TCHAR(horsemeters::label(Meter::Happiness))), FString(TEXT("HAPPINESS")));
    TestEqual(TEXT("Full bar"), fill(100), 1.f);
    TestEqual(TEXT("Partial bar"), fill(35), .35f, .001f);
    TestEqual(TEXT("Unknown fills nothing"), fill(kUnknown), 0.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHorseMetersValuesTest, "HorseGame.HorseMeters.Values",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FHorseMetersValuesTest::RunTest(const FString& Parameters)
{
    using namespace horsemeters;
    UHorseMeters* A = NewObject<UHorseMeters>(GetTransientPackage());
    UHorseMeters* B = NewObject<UHorseMeters>(GetTransientPackage());

    // Clients hold nothing until the server sends it.
    TestFalse(TEXT("Unknown before the server starts it"), A->IsKnown());
    TestEqual(TEXT("Unknown Health"), A->GetHealth(), kUnknown);

    A->StartLevels();
    B->StartLevels();
    TestTrue(TEXT("Known after starting"), A->IsKnown());
    TestEqual(TEXT("A Health starts"), A->GetHealth(), 100);
    TestEqual(TEXT("A Happiness starts"), A->GetHappiness(), 75);

    // Changing one value of one horse leaves the other value and the other horse alone.
    TestTrue(TEXT("Writable without an owner"), A->SetLevel(Meter::Health, 35));
    TestEqual(TEXT("A Health changed"), A->GetHealth(), 35);
    TestEqual(TEXT("A Happiness untouched"), A->GetHappiness(), 75);
    TestEqual(TEXT("B Health untouched"), B->GetHealth(), 100);
    TestEqual(TEXT("B Happiness untouched"), B->GetHappiness(), 75);

    B->SetLevel(Meter::Happiness, 20);
    TestEqual(TEXT("B Happiness changed"), B->GetHappiness(), 20);
    TestEqual(TEXT("B Health still full"), B->GetHealth(), 100);
    TestEqual(TEXT("A unaffected by B"), A->Get(Meter::Happiness), 75);
    TestEqual(TEXT("Get matches the Health accessor"), A->Get(Meter::Health), A->GetHealth());

    A->SetLevel(Meter::Happiness, 250);
    TestEqual(TEXT("Clamped on write"), A->GetHappiness(), 100);
    A->SetLevel(Meter::Health, -10);
    TestEqual(TEXT("Clamped at zero"), A->GetHealth(), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHorseMetersPrivacyTest, "HorseGame.HorseMeters.OwnerOnly",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FHorseMetersPrivacyTest::RunTest(const FString& Parameters)
{
    // RepIndex is assigned when a class first replicates; a test process may not have done that yet.
    UHorseMeters::StaticClass()->SetUpRuntimeReplicationData();
    TArray<FLifetimeProperty> Props;
    GetDefault<UHorseMeters>()->GetLifetimeReplicatedProps(Props);
    for (const TCHAR* Name : {TEXT("Health"), TEXT("Happiness")})
    {
        const FProperty* Property = FindFProperty<FProperty>(UHorseMeters::StaticClass(), Name);
        if (!TestNotNull(FString::Printf(TEXT("%s property"), Name), Property))
            continue;
        const FLifetimeProperty* Found =
            Props.FindByPredicate([&](const FLifetimeProperty& P) { return P.RepIndex == Property->RepIndex; });
        if (TestNotNull(FString::Printf(TEXT("%s replicates"), Name), Found))
            TestEqual(FString::Printf(TEXT("%s goes only to its owner"), Name), int32(Found->Condition), int32(COND_OwnerOnly));
    }
    TestTrue(TEXT("Replicated by default"), GetDefault<UHorseMeters>()->GetIsReplicated());
    return true;
}
#endif
