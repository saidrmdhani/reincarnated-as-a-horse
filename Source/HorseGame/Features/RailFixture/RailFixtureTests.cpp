#include "Components/CapsuleComponent.h"
#include "Features/RailFixture/RailFixture.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Pasture.h"
#include "PhysicsEngine/PhysicsSettings.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
constexpr EAutomationTestFlags RailTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

TOptional<FVector2f> HorseWindow(EHorseGait Gait)
{
    const auto* Horse = GetDefault<AHorseRunner>();
    const auto* Movement = Horse->GetCharacterMovement();
    return PastureRail::TakeoffWindow(AHorseRunner::GaitSpeed(Gait), Movement->JumpZVelocity,
                                      UPhysicsSettings::Get()->DefaultGravityZ * Movement->GravityScale,
                                      Horse->GetCapsuleComponent()->GetUnscaledCapsuleRadius(), 5); // lint-ok: capsule-as-body jump clearance
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRailJumpableAtGallop, "HorseGame.RailFixture.JumpableAtGallop", RailTestFlags)
bool FRailJumpableAtGallop::RunTest(const FString&)
{
    const auto Window = HorseWindow(EHorseGait::Gallop);
    if (!TestTrue(TEXT("A galloping horse has a takeoff window"), Window.IsSet()))
        return false;
    AddInfo(FString::Printf(TEXT("Gallop takeoff between rail-space X %.0f and %.0f"), Window->X, Window->Y));
    TestTrue(TEXT("The takeoff window is at least 1 m long"), Window->Y - Window->X >= 100);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRailBlocksWalking, "HorseGame.RailFixture.BlocksWalking", RailTestFlags)
bool FRailBlocksWalking::RunTest(const FString&)
{
    const auto* Movement = GetDefault<AHorseRunner>()->GetCharacterMovement();
    TestTrue(TEXT("The rail is taller than a step up"), PastureRail::Height > Movement->MaxStepHeight);
    TestFalse(TEXT("A walking horse cannot jump it"), HorseWindow(EHorseGait::Walk).IsSet());
    const auto* Rail = GetDefault<ARailFixture>();
    TestTrue(TEXT("The rail replicates"), Rail->GetIsReplicated());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRailSpace, "HorseGame.RailFixture.RailSpace", RailTestFlags)
bool FRailSpace::RunTest(const FString&)
{
    // A rail turned to face world +Y: forward is +Y, along the rail is -X.
    const FTransform Rail(FRotator(0, 90, 0), FVector(100, 200, 0));
    TestEqual(TEXT("Forward"), PastureRail::ToRailSpace(Rail, FVector(100, 300, 30)), FVector(100, 0, 30), 0.01);
    TestEqual(TEXT("Along"), PastureRail::ToRailSpace(Rail, FVector(50, 200, 0)), FVector(0, 50, 0), 0.01);
    TestEqual(TEXT("Fixed rail is at the origin facing +X"), PastureRail::FixedTransform().GetLocation(), FVector::ZeroVector);
    return true;
}

#endif
