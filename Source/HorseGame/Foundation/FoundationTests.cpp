#include "Foundation/PastureFeature.h"
#include "Misc/AutomationTest.h"
#include "Pasture.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "PhysicsEngine/PhysicsSettings.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeatureList, "HorseGame.Foundation.FeatureList", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FFeatureList::RunTest(const FString&)
{
    TestTrue(TEXT("Exact"), UPastureFeature::IsListed(TEXT("RailFixture,RailJumpProbe"), TEXT("RailJumpProbe")));
    TestTrue(TEXT("Case and spaces"), UPastureFeature::IsListed(TEXT(" railfixture "), TEXT("RailFixture")));
    TestFalse(TEXT("No prefix match"), UPastureFeature::IsListed(TEXT("Rail"), TEXT("RailFixture")));
    TestFalse(TEXT("Empty"), UPastureFeature::IsListed(TEXT(""), TEXT("RailFixture")));
    TestTrue(TEXT("Entry map has the arena"), APastureState::UsesBuiltInArena(TEXT("UEDPIE_0_Entry")));
    TestFalse(TEXT("Other maps bring their own ground"), APastureState::UsesBuiltInArena(TEXT("TrailTest")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBufferHitch, "HorseGame.Foundation.JumpBufferHitch",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBufferHitch::RunTest(const FString&)
{
    FRidingJumpBuffer Buffer;
    Buffer.Consume(true, false, .01f);
    TestFalse(TEXT("Stale on the first grounded poll"), Buffer.Consume(false, true, .5f));
    Buffer.Consume(true, false, .25f);
    TestFalse(TEXT("Stall between airborne press and touchdown consumes the window"), Buffer.Consume(false, true, .01f));
    Buffer.Consume(true, false, .01f);
    Buffer.Consume(false, false, .14f);
    TestFalse(TEXT("Expired before the grounded poll"), Buffer.Consume(false, true, .03f));
    Buffer.Consume(true, false, .03f);
    TestTrue(TEXT("Recent press fires once"), Buffer.Consume(false, true, .03f) && !Buffer.Consume(false, true, .03f));
    return true;
}
// The native tests (Tools/check Foundation) reason about horse::* values. This is the one place
// that proves the engine-side horse still has those values, so the two tiers cannot drift apart.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRulesMatchEngine, "HorseGame.Foundation.RulesMatchEngine",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FRulesMatchEngine::RunTest(const FString&)
{
    const auto* Horse = GetDefault<AHorseRunner>();
    const auto* Movement = Horse->GetCharacterMovement();
    const auto* Capsule = Horse->GetCapsuleComponent();
    TestEqual(TEXT("Capsule radius"), Capsule->GetUnscaledCapsuleRadius(), horse::kCapsuleRadius); // lint-ok: capsule-as-body checks the rule itself
    TestEqual(TEXT("Capsule half height"), Capsule->GetUnscaledCapsuleHalfHeight(), horse::kCapsuleHalfHeight);
    TestEqual(TEXT("Step height"), Movement->MaxStepHeight, horse::kMaxStepHeight);
    TestEqual(TEXT("Jump"), Movement->JumpZVelocity, horse::kJumpZVelocity);
    TestEqual(TEXT("Turn rate"), float(Movement->RotationRate.Yaw), horse::kTurnRateDeg);
    TestEqual(TEXT("Gravity"), UPhysicsSettings::Get()->DefaultGravityZ * Movement->GravityScale, horse::kDefaultGravityZ);
    TestEqual(TEXT("Walk speed"), Movement->MaxWalkSpeed, horse::speed(horse::Gait::Walk));
    for (int32 I = 0; I < horse::kGaitCount; ++I)
        TestEqual(FString::Printf(TEXT("Gait %d"), I), AHorseRunner::GaitSpeed(EHorseGait(I)), horse::kGaitSpeed[I]);
    return true;
}
#endif
