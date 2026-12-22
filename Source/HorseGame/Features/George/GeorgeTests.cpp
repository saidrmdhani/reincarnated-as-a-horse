#include "Features/George/George.h"
#include "Features/George/GeorgeProbe.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
// The rules of his day are plain C++ and have their own native tests. These cover what only Unreal
// knows: class defaults and how the feature is found by name.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeorgeNewsDefaults, "HorseGame.George.NewsStartsAtRest",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FGeorgeNewsDefaults::RunTest(const FString& Parameters)
{
    // A client that hears nothing yet must not think he carries an apple or wants one.
    const FGeorgeNews News;
    TestEqual(TEXT("Carries nothing"), int32(News.Carrying), int32(george::kNothing));
    TestEqual(TEXT("Wants nothing"), int32(News.Target), int32(george::kNothing));
    TestFalse(TEXT("Oats not poured"), News.bFed);
    TestFalse(TEXT("Rail not mended"), News.bMended);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeorgeDefaultState, "HorseGame.George.StateBeforeNews",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FGeorgeDefaultState::RunTest(const FString& Parameters)
{
    const george::State State = GetDefault<AGeorge>()->GetState();
    TestEqual(TEXT("Carries nothing"), int32(State.carrying), int32(george::kNothing));
    TestTrue(TEXT("The act is one he has"), int32(State.act) >= 0 && int32(State.act) < george::kActs);
    TestTrue(TEXT("The chore is one he has"), int32(State.chore) >= 0 && int32(State.chore) < george::kChores);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeorgePropDefaults, "HorseGame.George.PropsAreBitableUntilCarried",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FGeorgePropDefaults::RunTest(const FString& Parameters)
{
    const AGeorgeProp* Prop = GetDefault<AGeorgeProp>();
    TestEqual(TEXT("One grip on the ground"), Prop->GripCount(), 1);
    TestFalse(TEXT("Not in his hands"), Prop->IsCarried());
    TestFalse(TEXT("Never a balance bale"), Prop->CountsAsBalanceBale());
    TestEqual(TEXT("Number is the prop plus one"), Prop->Which(), Prop->Number - 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeorgeFeatureNames, "HorseGame.George.FeaturesAreFoundByName",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FGeorgeFeatureNames::RunTest(const FString& Parameters)
{
    const UGeorgeFeature* Feature = GetDefault<UGeorgeFeature>();
    TestEqual(TEXT("Listed by its own name"), Feature->FeatureName(), FString(TEXT("George")));
    TestTrue(TEXT("A session lists him"), UPastureFeature::IsListed(TEXT("PaddockField, george"), Feature->FeatureName()));
    TestFalse(TEXT("Normal play does not"), UPastureFeature::IsListed(TEXT("PaddockField,PaddockMouth"), Feature->FeatureName()));
    // Tools/test-server.sh counts passes under these names.
    TestEqual(TEXT("Two riders"), GetDefault<UGeorgeProbeFeature>()->FeatureName(), FString(TEXT("GeorgeProbe")));
    TestEqual(TEXT("Late joiner"), GetDefault<UGeorgeLateProbeFeature>()->FeatureName(), FString(TEXT("GeorgeLateProbe")));
    return true;
}
#endif
