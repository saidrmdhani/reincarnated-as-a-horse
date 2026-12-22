#include "Features/PaddockFlop/FlopMotion.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Pasture.h"
#include "Misc/AutomationTest.h"
#include "Serialization/BitReader.h"
#include "Serialization/BitWriter.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPaddockFlopRecovery, "HorseGame.PaddockFlop.RecoveryGeneration",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPaddockFlopRecovery::RunTest(const FString& Parameters)
{
    // Exercise the same packed serializer used for the replicated posture value.
    for (const uint32 Generation : {0u, 127u, 128u, MAX_uint32})
    {
        FPaddockPostureState Original;
        Original.Posture = EPaddockPosture::Braced;
        Original.Recovery = Generation;
        Original.Flops = uint8(Generation);
        FBitWriter Writer(64, true);
        bool Ok = false;
        Original.NetSerialize(Writer, nullptr, Ok);
        TestTrue(TEXT("Posture serialization succeeds"), Ok);
        FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
        FPaddockPostureState Decoded;
        Decoded.NetSerialize(Reader, nullptr, Ok);
        TestTrue(TEXT("Posture and recovery generation round trip together"), Ok && Original == Decoded);
    }

    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    AHorseRunner* Horse = World->SpawnActor<AHorseRunner>(FVector::ZeroVector, FRotator::ZeroRotator);
    auto* Body = NewObject<UPaddockFlop>(Horse);
    Body->RegisterComponent();
    const uint32 First = Body->Pose.Recovery;
    const auto Toggle = [Body](uint32 Generation, bool bSawDown)
    {
        Body->ServerToggleFlop_Implementation(Generation, bSawDown);
    };

    Toggle(First, false);
    TestTrue(TEXT("First tap falls"), Body->IsDown());
    Toggle(First, false);
    TestFalse(TEXT("Second tap stands even before the fall replicates"), Body->IsDown());
    TestEqual(TEXT("A deliberate stand keeps the recovery generation"), Body->Pose.Recovery, First);

    Toggle(First, false);
    TestTrue(TEXT("A later tap falls again"), Body->IsDown());
    Toggle(First, true);
    TestFalse(TEXT("A tap from down stands"), Body->IsDown());
    Toggle(First, true);
    TestTrue(TEXT("A second tap from down falls before the stand replicates"), Body->IsDown());

    // The response to the stand above can arrive after the rider sees this newer flop.
    const FVector Fallen = Horse->GetActorLocation();
    Body->ClientRecovered_Implementation(Fallen + FVector(1200, 0, 0), 0, uint8(Body->Pose.Flops - 1));
    TestTrue(TEXT("A late stand response leaves a newer flop in place"), Horse->GetActorLocation().Equals(Fallen, .1));
    Body->ClientRecovered_Implementation(Fallen + FVector(50, 0, 0), 0, Body->Pose.Flops);
    TestTrue(TEXT("A response that beats its standing posture still applies"), Horse->GetActorLocation().Equals(Fallen + FVector(50, 0, 0), .1));
    Horse->SetActorLocation(Fallen);

    // This is the same public recovery operation used by the bounds guard and resets.
    Body->Rescue();
    const uint32 Recovered = Body->Pose.Recovery;
    TestNotEqual(TEXT("External recovery advances the generation"), Recovered, First);
    Toggle(First, true);
    TestFalse(TEXT("A stale standing request cannot collapse after recovery"), Body->IsDown());
    Toggle(First, false);
    Body->ServerPose_Implementation(EPaddockPosture::Tail, First);
    Body->ServerPose_Implementation(EPaddockPosture::Braced, First);
    TestFalse(TEXT("Stale collapse, tail and brace requests cannot undo recovery"), Body->IsDown());
    Toggle(Recovered, false);
    TestTrue(TEXT("A fresh request can fall after recovery"), Body->IsDown());
    Toggle(First, true);
    TestFalse(TEXT("A stale explicit stand still lets a down rider recover"), Body->IsDown());

    World->DestroyWorld(false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPaddockFlopRules, "HorseGame.PaddockFlop.ConsentAndMotion",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPaddockFlopRules::RunTest(const FString& Parameters)
{
    using namespace PaddockFlopMotion;
    using Pose = EPaddockPosture;
    for (Pose State : {Pose::Standing, Pose::Limp, Pose::Towed, Pose::Braced})
        TestFalse(TEXT("unavailable or occupied"), CanTow(State, false, 270, 0));
    TestFalse(TEXT("cannot form a cycle"), CanTow(Pose::Tail, true, 270, 0));
    TestFalse(TEXT("out of range"), CanTow(Pose::Tail, false, 550, 0));
    TestFalse(TEXT("protected on release"), CanTow(Pose::Tail, false, 270, .3));
    TestTrue(TEXT("willing and free"), CanTow(Pose::Tail, false, 270, 0));

    const FVector Up = FVector::UpVector, Z = FVector::ZeroVector;
    const FVector Slope = FVector(.4, 0, 1.).GetSafeNormal();
    const double Dt = 1. / 90.;
    TestTrue(TEXT("slack gives no push"), Advance(Z, Up, FVector(20, 0, 0), -980, Dt).IsZero());
    TestTrue(TEXT("tail pulls"), Advance(Z, Up, FVector(95, 0, 0), -980, Dt).X > 0);
    TestTrue(TEXT("downhill motion"), Advance(Z, Slope, Z, -980, Dt).X > 0);
    TestTrue(TEXT("speed capped"), Advance(FVector(1800, 0, 0), Z, Z, -980, Dt).Size() < 1361);
    FVector V(350, 0, 0);
    for (int32 Step = 0; Step < 450; ++Step)
        V = Advance(V, Up, Z, -980, Dt);
    TestTrue(TEXT("eventually settles"), V.IsZero());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPaddockNudge, "HorseGame.PaddockFlop.KickNudge",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPaddockNudge::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    AHorseRunner* Target = World->SpawnActor<AHorseRunner>(FVector::ZeroVector, FRotator::ZeroRotator);
    AHorseRunner* Kicker = World->SpawnActor<AHorseRunner>(FVector(220, 0, 0), FRotator::ZeroRotator);
    AHorseRunner* Other = World->SpawnActor<AHorseRunner>(FVector(220, 150, 0), FRotator::ZeroRotator);
    auto* Body = NewObject<UPaddockFlop>(Target);
    Body->RegisterComponent();
    auto* Move = Target->GetCharacterMovement();
    Move->Activate(true);
    Move->SetMovementMode(MOVE_Walking);

    TestFalse(TEXT("A horse cannot nudge itself"), Body->TryNudge(Target, FVector::ForwardVector));
    TestFalse(TEXT("A missing kicker cannot nudge"), Body->TryNudge(nullptr, FVector::ForwardVector));
    TestFalse(TEXT("A vertical direction cannot nudge"), Body->TryNudge(Kicker, FVector::UpVector));
    Kicker->SetActorLocation(FVector(800, 0, 0));
    TestFalse(TEXT("A distant kicker cannot nudge"), Body->TryNudge(Kicker, FVector::ForwardVector));
    Kicker->SetActorLocation(FVector(220, 0, 0));
    TestFalse(TEXT("A standing rider has not consented to a launch"), Body->TryLaunch(Kicker, FVector::ForwardVector));
    TestTrue(TEXT("A grounded standing rider receives a nudge"), Body->TryNudge(Kicker, FVector::ForwardVector));
    Move->ApplyAccumulatedForces(1.f / 60.f);
    TestTrue(TEXT("The impulse is horizontal and bounded"), Move->Velocity.Equals(FVector(280, 0, 0), .01));
    TestTrue(TEXT("The rider stays standing and can move"), !Body->IsDown() && Move->IsMovingOnGround());
    TestFalse(TEXT("A different kicker cannot bypass target protection"), Body->TryNudge(Other, FVector::ForwardVector));
    Move->ApplyAccumulatedForces(1.f / 60.f);
    TestTrue(TEXT("The second attempt added no impulse"), Move->Velocity.Equals(FVector(280, 0, 0), .01));

    Body->RequestLaunch();
    TestTrue(TEXT("The rider can still opt in to a launch"), Body->IsLaunchReady());
    TestFalse(TEXT("A braced rider is not given the ordinary nudge"), Body->TryNudge(Kicker, FVector::ForwardVector));
    TestTrue(TEXT("The opted-in launch remains available"), Body->TryLaunch(Kicker, FVector::ForwardVector));
    Move->Velocity = FVector::ZeroVector;
    Body->Rescue();
    Move->ApplyAccumulatedForces(1.f / 60.f);
    TestTrue(TEXT("Recovery clears queued forces"), Move->Velocity.IsZero());
    Move->SetMovementMode(MOVE_Walking);
    TestFalse(TEXT("Recovery protects against an immediate nudge"), Body->TryNudge(Kicker, FVector::ForwardVector));
    World->DestroyWorld(false);
    return true;
}
#endif
