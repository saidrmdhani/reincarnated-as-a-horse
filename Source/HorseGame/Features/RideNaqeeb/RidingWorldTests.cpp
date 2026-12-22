#include "Foundation/HorseBody.h"
#include "Features/RideNaqeeb/RideNaqeeb.h"
#include "Features/PineValley/ValleyMotion.h"
#include "Foundation/RidingMovement.h"
#include "Pasture.h"
#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/StaticMesh.h"
#if WITH_EDITOR
#include "StaticMeshCompiler.h"
#endif
#include "Components/StaticMeshComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Serialization/BitReader.h"
#include "Serialization/BitWriter.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
struct FRidingWorld
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    AHorseRunner* Horse;
    URidingMovement* Move;

    FRidingWorld()
    {
        Box({0, 0, -50}, {8000, 8000, 50});
        Horse = World->SpawnActor<AHorseRunner>(FVector(0, 0, 90.15), FRotator::ZeroRotator);
        Move = CastChecked<URidingMovement>(Horse->GetCharacterMovement());
        Move->bRunPhysicsWithNoController = true;
        Horse->RequestGait(EHorseGait::Gallop);
        Move->SetMovementMode(MOVE_Walking);
    }

    ~FRidingWorld() { World->DestroyWorld(false); }

    void Box(FVector Location, FVector Extent)
    {
        auto* Shape = NewObject<UBoxComponent>(World->GetWorldSettings());
        Shape->InitBoxExtent(Extent);
        Shape->SetWorldLocation(Location);
        Shape->SetCollisionProfileName(TEXT("BlockAll"));
        Shape->RegisterComponent();
    }

    void Reset(FVector At, double Yaw)
    {
        Horse->SetActorLocationAndRotation(At, FRotator(0, Yaw, 0), false, nullptr, ETeleportType::TeleportPhysics);
        Move->StopMovementImmediately();
        Move->SetMovementMode(MOVE_Walking);
    }

    FVector Ride(int32 Rate, int32 Turn, bool Hitch)
    {
        Reset({0, 0, 90.15}, 0);
        Move->Steering = Turn;
        auto Step = [&](float Dt)
        {
            Horse->AddMovementInput(Horse->GetActorForwardVector().RotateAngleAxis(45. * Turn, FVector::UpVector));
            Move->TickComponent(Dt, LEVELTICK_All, &Move->PrimaryComponentTick);
        };
        if (Hitch)
        {
            Step(.5f);
            Step(.5f);
        }
        else
            for (int32 Frame = 0; Frame < Rate; ++Frame)
                Step(1.f / Rate);
        for (int32 I = 0; I < Rate; ++I)
            Step(1.f / Rate);
        return Horse->GetActorLocation();
    }
};

constexpr auto RidingFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRidingAcceleration, "HorseGame.RideNaqeeb.Acceleration", RidingFlags)
bool FRidingAcceleration::RunTest(const FString&)
{
    FRidingWorld Scene;
    float Previous = 0;
    for (uint8 Gait = 0; Gait < 4; ++Gait)
    {
        Scene.Horse->RequestGait(EHorseGait(Gait));
        const float Limit = Scene.Move->GetMaxAcceleration();
        TestTrue(TEXT("Higher gaits accelerate more strongly"), Limit > Previous);
        TestTrue(TEXT("Acceleration stays within the configured engine maximum"), Limit <= Scene.Move->MaxAcceleration);
        Previous = Limit;
        auto* Data = static_cast<FNetworkPredictionData_Client_Character*>(Scene.Move->GetPredictionData_Client());
        const auto Saved = Data->CreateSavedMove();
        Saved->SetMoveFor(Scene.Horse, .01f, FVector::ForwardVector, *Data);
        Scene.Horse->RequestGait(EHorseGait::Walk);
        Scene.Move->UpdateFromCompressedFlags(Saved->GetCompressedFlags());
        TestEqual(TEXT("Replayed gait restores acceleration"), Scene.Move->GetMaxAcceleration(), Limit);
    }
    Scene.Move->SetMovementMode(MOVE_Falling);
    TestEqual(TEXT("Air control retains the engine acceleration limit"), Scene.Move->GetMaxAcceleration(), Scene.Move->MaxAcceleration);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRidingLiveInputAfterReplay, "HorseGame.RideNaqeeb.LiveInputAfterReplay", RidingFlags)
bool FRidingLiveInputAfterReplay::RunTest(const FString&)
{
    FRidingWorld Scene;
    auto* Data = static_cast<FNetworkPredictionData_Client_Character*>(Scene.Move->GetPredictionData_Client());
    Scene.Horse->RequestGait(EHorseGait::Walk);
    Scene.Move->Steering = -1;
    Scene.Move->FaceController = false;
    const auto OldMove = Data->CreateSavedMove();
    OldMove->SetMoveFor(Scene.Horse, .01f, FVector::ForwardVector, *Data);
    Data->SavedMoves.Add(OldMove);
    Data->bUpdatePosition = true;

    Scene.Horse->RequestGait(EHorseGait::Gallop);
    Scene.Move->Steering = 1;
    Scene.Move->FaceController = true;
    Scene.Move->bSustainJump = true;
    TestTrue(TEXT("A saved move was replayed"), Scene.Move->ClientUpdatePositionAfterServerUpdate());
    TestEqual(TEXT("Replay preserves the newly selected gait"), Scene.Horse->Gait, EHorseGait::Gallop);
    TestEqual(TEXT("Replay preserves the current steering"), Scene.Move->Steering, int8(1));
    TestTrue(TEXT("Replay preserves current facing mode"), Scene.Move->FaceController);
    TestTrue(TEXT("Replay preserves the current jump hold"), Scene.Move->bSustainJump);
    TestEqual(TEXT("Current gait speed is restored"), Scene.Move->MaxWalkSpeed, AHorseRunner::GaitSpeed(EHorseGait::Gallop));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRidingSpinMove, "HorseGame.RideNaqeeb.SpinMove", RidingFlags)
bool FRidingSpinMove::RunTest(const FString&)
{
    FRidingWorld Scene;
    auto* Data = static_cast<FNetworkPredictionData_Client_Character*>(Scene.Move->GetPredictionData_Client());
    Scene.Move->bSustainJump = true;
    const uint8 Request = Scene.Move->QueueSpinMove();
    const auto Saved = Data->CreateSavedMove();
    Saved->SetMoveFor(Scene.Horse, .04f, FVector::ForwardVector, *Data);
    const auto Repeated = Data->CreateSavedMove();
    Repeated->SetMoveFor(Scene.Horse, .04f, FVector::ForwardVector, *Data);
    TestFalse(TEXT("Spin requests are not merged with another movement"), Saved->CanCombineWith(Repeated, Scene.Horse, .2f));
    TestTrue(TEXT("Spin movement is retransmitted when unacknowledged"), Saved->IsImportantMove(Repeated));

    int32 Replays = 0;
    uint8 ReplayId = 0;
    Scene.Move->ReplaySpinMove.AddLambda([&](uint8 Id) { ++Replays; ReplayId = Id; });
    Saved->PrepMoveFor(Scene.Horse);
    Repeated->PrepMoveFor(Scene.Horse);
    TestTrue(TEXT("Only the initiating move replays the spin"), Replays == 1 && ReplayId == Request);

    FRidingNetworkMove Payload;
    Payload.ClientFillNetworkMoveData(*Saved.Get(), FCharacterNetworkMoveData::ENetworkMoveType::NewMove);
    FBitWriter Writer(4096, true);
    TestTrue(TEXT("Spin movement serializes"), Payload.Serialize(*Scene.Move, Writer, nullptr, FCharacterNetworkMoveData::ENetworkMoveType::NewMove));
    FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
    FRidingNetworkMove Read;
    TestTrue(TEXT("Spin movement deserializes"), Read.Serialize(*Scene.Move, Reader, nullptr, FCharacterNetworkMoveData::ENetworkMoveType::NewMove));
    TestEqual(TEXT("Spin identifier survives transmission"), Read.SpinRequest, Request);
    TestEqual(TEXT("Jump hold survives transmission"), Read.bSustainJump, uint8(1));
    FRidingNetworkMove WithoutSpin = Payload;
    WithoutSpin.SpinRequest = 0;
    FBitWriter EmptyWriter(4096, true);
    TestTrue(TEXT("Movement without a spin serializes"), WithoutSpin.Serialize(*Scene.Move, EmptyWriter, nullptr, FCharacterNetworkMoveData::ENetworkMoveType::NewMove));
    TestEqual(TEXT("A spin adds one identifier byte"), Writer.GetNumBits() - EmptyWriter.GetNumBits(), int64(8));
    FBitReader EmptyReader(EmptyWriter.GetData(), EmptyWriter.GetNumBits());
    TestTrue(TEXT("Movement without a spin deserializes"), Read.Serialize(*Scene.Move, EmptyReader, nullptr, FCharacterNetworkMoveData::ENetworkMoveType::NewMove));
    TestEqual(TEXT("A reused payload clears its old identifier"), Read.SpinRequest, uint8(0));

    const auto Last = Data->CreateSavedMove();
    Last->SetMoveFor(Scene.Horse, .2f, FVector::ForwardVector, *Data);
    const auto Idle = Data->CreateSavedMove();
    Idle->SetMoveFor(Scene.Horse, .01f, FVector::ForwardVector, *Data);
    Payload.ClientFillNetworkMoveData(*Idle.Get(), FCharacterNetworkMoveData::ENetworkMoveType::NewMove);
    TestEqual(TEXT("Redundant requests expire"), Payload.SpinRequest, uint8(0));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRidingJumpHeight, "HorseGame.RideNaqeeb.JumpHeight", RidingFlags)
bool FRidingJumpHeight::RunTest(const FString&)
{
    auto Apex = [](int32 Rate, bool Held)
    {
        FRidingWorld Scene;
        const double Ground = Scene.Horse->GetActorLocation().Z;
        Scene.Horse->Jump();
        Scene.Move->bSustainJump = Held;
        double Top = Ground;
        for (int32 Frame = 0; Frame < Rate; ++Frame)
        {
            Scene.Move->TickComponent(1.f / Rate, LEVELTICK_All, &Scene.Move->PrimaryComponentTick);
            Scene.Horse->StopJumping();
            Top = FMath::Max(Top, Scene.Horse->GetActorLocation().Z);
        }
        return Top - Ground;
    };
    const double ReferenceTap = Apex(240, false);
    const double ReferenceHold = Apex(240, true);
    AddInfo(FString::Printf(TEXT("Jump apex: tap %.2f cm, hold %.2f cm"), ReferenceTap, ReferenceHold));
    TestTrue(TEXT("A tap keeps the ordinary jump"), ReferenceTap > 85 && ReferenceTap < 95);
    TestTrue(TEXT("Holding adds a modest controllable rise"), ReferenceHold > ReferenceTap + 15 && ReferenceHold < ReferenceTap + 35);
    for (const int32 Rate : {30, 60, 120})
    {
        TestEqual(TEXT("Tap apex is consistent across frame rates"), Apex(Rate, false), ReferenceTap, 1.0);
        TestEqual(TEXT("Held apex is consistent across frame rates"), Apex(Rate, true), ReferenceHold, 1.0);
    }
    auto Launch = [](bool Held)
    {
        FRidingWorld Scene;
        Scene.Move->SetMovementMode(MOVE_Falling);
        Scene.Move->Velocity.Z = 300;
        Scene.Move->bSustainJump = Held;
        const double Start = Scene.Horse->GetActorLocation().Z;
        double Top = Start;
        for (int32 Frame = 0; Frame < 60; ++Frame)
        {
            Scene.Move->TickComponent(1.f / 60, LEVELTICK_All, &Scene.Move->PrimaryComponentTick);
            Top = FMath::Max(Top, Scene.Horse->GetActorLocation().Z);
        }
        return Top - Start;
    };
    TestEqual(TEXT("Holding jump cannot extend an unrelated launch"), Launch(true), Launch(false), .1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRidingCoyote, "HorseGame.RideNaqeeb.CoyoteJump", RidingFlags)
bool FRidingCoyote::RunTest(const FString&)
{
    FRidingWorld Scene;
    auto WalkOff = [&]()
    {
        Scene.Horse->StopJumping();
        Scene.Reset({0, 0, 1000}, 0);
        Scene.Move->Velocity.Z = -1;
        Scene.Move->SetMovementMode(MOVE_Falling);
    };
    WalkOff();
    TestTrue(TEXT("Walking off arms a late jump"), Scene.Move->CanUseCoyoteJump());
    auto* Data = static_cast<FNetworkPredictionData_Client_Character*>(Scene.Move->GetPredictionData_Client());
    const auto Saved = Data->CreateSavedMove();
    Saved->SetMoveFor(Scene.Horse, .01f, FVector::ForwardVector, *Data);
    const auto Next = Data->CreateSavedMove();
    Next->SetMoveFor(Scene.Horse, .01f, FVector::ForwardVector, *Data);
    TestFalse(TEXT("Moves inside the grace window are not combined"), Saved->CanCombineWith(Next, Scene.Horse, .1f));
    Scene.Move->CoyoteTimeLeft = .01f;
    Saved->PrepMoveFor(Scene.Horse);
    TestEqual(TEXT("Replay restores the original grace window"), Scene.Move->CoyoteTimeLeft, URidingMovement::CoyoteWindow);

    int32 Takeoffs = 0;
    Scene.Horse->CoyoteJumped.AddLambda([&Takeoffs]() { ++Takeoffs; });
    Scene.Horse->Jump();
    Scene.Horse->CheckJumpInput(.01f);
    TestTrue(TEXT("Late jump launches upwards"), Scene.Move->Velocity.Z > 0);
    TestEqual(TEXT("Late takeoff notifies spin jump"), Takeoffs, 1);
    TestFalse(TEXT("Late jump consumes grace"), Scene.Move->CanUseCoyoteJump());
    const auto JumpMove = Data->CreateSavedMove();
    JumpMove->SetMoveFor(Scene.Horse, .01f, FVector::ForwardVector, *Data);
    JumpMove->PrepMoveFor(Scene.Horse);
    TestTrue(TEXT("The jump move retains pre-takeoff grace for correction replay"), Scene.Move->CanUseCoyoteJump());
    Scene.Move->CoyoteTimeLeft = 0;
    Scene.Horse->StopJumping();
    Scene.Horse->Jump();
    Scene.Horse->CheckJumpInput(.01f);
    TestEqual(TEXT("A second jump is not granted"), Takeoffs, 1);

    WalkOff();
    Scene.Move->StartNewPhysics(URidingMovement::CoyoteWindow + .03f, 0);
    TestFalse(TEXT("Grace expires in simulated movement time"), Scene.Move->CanUseCoyoteJump());
    Scene.Horse->Jump();
    Scene.Horse->CheckJumpInput(.01f);
    TestTrue(TEXT("Expired jump cannot launch"), Scene.Move->Velocity.Z <= 0);
    Scene.Horse->StopJumping();

    WalkOff();
    Scene.Move->SetMovementMode(MOVE_Walking);
    TestFalse(TEXT("Landing clears the old grace window"), Scene.Move->CanUseCoyoteJump());
    Scene.Reset({0, 0, 1000}, 0);
    Scene.Move->Velocity.Z = 200;
    Scene.Move->SetMovementMode(MOVE_Falling);
    TestFalse(TEXT("Upward launches do not grant another jump"), Scene.Move->CanUseCoyoteJump());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRidingCoyoteCorrection, "HorseGame.RideNaqeeb.CoyoteCorrection", RidingFlags)
bool FRidingCoyoteCorrection::RunTest(const FString&)
{
    FRidingWorld Scene;
    Scene.Reset({0, 0, 1000}, 0);
    Scene.Move->Activate(true);
    Scene.Move->Velocity.Z = -1;
    Scene.Move->SetMovementMode(MOVE_Falling);
    const uint8 Falling = Scene.Move->PackNetworkMovementMode();
    Scene.Move->SetMovementMode(MOVE_Walking);
    const uint8 Walking = Scene.Move->PackNetworkMovementMode();
    auto* Data = static_cast<FNetworkPredictionData_Client_Character*>(Scene.Move->GetPredictionData_Client());
    auto Correct = [&](float Timestamp, uint8 Mode)
    {
        const auto Saved = Data->CreateSavedMove();
        Saved->SetMoveFor(Scene.Horse, .01f, FVector::ZeroVector, *Data);
        Saved->TimeStamp = Timestamp;
        Data->SavedMoves.Add(Saved);
        Scene.Move->ClientAdjustPosition_Implementation(Timestamp, Scene.Horse->GetActorLocation(),
            FVector(0, 0, -50), static_cast<FMovementBaseInterfaceData*>(nullptr), NAME_None,
            false, false, Mode, TOptional<FRotator>());
    };

    Correct(1.f, Falling);
    TestTrue(TEXT("The real correction was applied"), Scene.Move->IsFalling() && Data->bUpdatePosition);
    TestFalse(TEXT("An adjustment into falling does not invent ledge grace"), Scene.Move->CanUseCoyoteJump());
    Scene.Move->CoyoteTimeLeft = .04f;
    Correct(2.f, Falling);
    TestEqual(TEXT("A correction that stays falling preserves existing grace"), Scene.Move->CoyoteTimeLeft, .04f);
    Correct(3.f, Walking);
    TestFalse(TEXT("A corrected landing clears grace"), Scene.Move->CanUseCoyoteJump());
    Scene.Move->Velocity.Z = -1;
    Scene.Move->SetMovementMode(MOVE_Falling);
    TestTrue(TEXT("A later physical walk-off still grants grace"), Scene.Move->CanUseCoyoteJump());
    return true;
}

// A retry is not a new action when a correction lands the horse early.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRidingJumpRetryCorrection, "HorseGame.RideNaqeeb.JumpRetryCorrection", RidingFlags)
bool FRidingJumpRetryCorrection::RunTest(const FString&)
{
    FRidingWorld Scene;
    Scene.Move->Activate(true);
    const FVector Ground = Scene.Horse->GetActorLocation();
    const uint8 Walking = Scene.Move->PackNetworkMovementMode();
    auto* Data = static_cast<FNetworkPredictionData_Client_Character*>(Scene.Move->GetPredictionData_Client());

    // The local action has already taken off. Record its move in the same
    // post-CheckJumpInput state in which CMC records a predicted move.
    Scene.Horse->Jump();
    Scene.Horse->CheckJumpInput(.01f);
    if (!TestTrue(TEXT("The original input really took off"), Scene.Move->IsFalling() && Scene.Move->Velocity.Z > 0))
        return false;
    const auto Initial = Data->CreateSavedMove();
    Initial->SetMoveFor(Scene.Horse, .01f, FVector::ZeroVector, *Data);
    Initial->TimeStamp = 1.f;

    // This later move repeats the already-consumed jump bit while the rider
    // is falling, as the forgiven-input retry path can do. It is not a fresh
    // physical press and does not cause another takeoff in the local timeline.
    const float BeforeRetryVelocity = Scene.Move->Velocity.Z;
    Scene.Horse->ClearJumpInput(.01f);
    Scene.Horse->ACharacter::Jump(); // same base call as the internal forgiveness retry
    Scene.Horse->CheckJumpInput(.01f);
    if (!TestTrue(TEXT("The retry is still in the original airborne flight"),
                  Scene.Move->IsFalling() && !Scene.Horse->bWasJumping && Scene.Horse->JumpCurrentCount == 1 &&
                  FMath::IsNearlyEqual(Scene.Move->Velocity.Z, BeforeRetryVelocity)))
        return false;
    const auto Retry = Data->CreateSavedMove();
    Retry->SetMoveFor(Scene.Horse, .01f, FVector::ZeroVector, *Data);
    Retry->TimeStamp = 2.f;
    if (!TestTrue(TEXT("The retry move really carries the jump bit"),
                  !!(Retry->GetCompressedFlags() & FSavedMove_Character::FLAG_JumpPressed)))
        return false;
    Data->SavedMoves.Add(Initial);
    Data->SavedMoves.Add(Retry);
    Scene.Horse->StopJumping(); // the live physical input has been released

    // The server landed first and acknowledges only the initiating move. The
    // retry remains unacknowledged and must replay against that correction.
    Scene.Move->ClientAdjustPosition_Implementation(1.f, Ground, FVector::ZeroVector,
        static_cast<FMovementBaseInterfaceData*>(nullptr), NAME_None, false, false,
        Walking, TOptional<FRotator>());
    if (!TestTrue(TEXT("A real early-landing correction was applied and queued replay"),
                  Scene.Move->IsMovingOnGround() && Data->bUpdatePosition))
        return false;
    if (!TestTrue(TEXT("The correction acknowledged only the initiating move"),
                  Data->SavedMoves.Num() == 1 && Data->SavedMoves[0] == Retry))
        return false;
    if (!TestTrue(TEXT("The retry was actually replayed"), Scene.Move->ClientUpdatePositionAfterServerUpdate()))
        return false;
    TestTrue(TEXT("Replaying a retry cannot produce a second takeoff"),
             Scene.Move->IsMovingOnGround() && Scene.Horse->GetActorLocation().Z <= Ground.Z + .1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRidingJumpEdgeCorrection, "HorseGame.RideNaqeeb.JumpEdgeCorrection", RidingFlags)
bool FRidingJumpEdgeCorrection::RunTest(const FString&)
{
    FRidingWorld Scene;
    Scene.Move->Activate(true);
    const FVector Ground = Scene.Horse->GetActorLocation();
    const uint8 Walking = Scene.Move->PackNetworkMovementMode();
    auto* Data = static_cast<FNetworkPredictionData_Client_Character*>(Scene.Move->GetPredictionData_Client());

    // The authority acknowledges an earlier ordinary ground move, not the
    // following jump. Exercise the public base-class Jump() entry point.
    const auto GroundMove = Data->CreateSavedMove();
    GroundMove->SetMoveFor(Scene.Horse, .01f, FVector::ZeroVector, *Data);
    GroundMove->TimeStamp = 1.f;
    ACharacter* Character = Scene.Horse;
    Character->Jump();
    Character->CheckJumpInput(.01f);
    if (!TestTrue(TEXT("The direct input really initiated a jump"), Scene.Move->IsFalling() && Scene.Move->Velocity.Z > 0))
        return false;
    const auto JumpMove = Data->CreateSavedMove();
    JumpMove->SetMoveFor(Scene.Horse, .01f, FVector::ZeroVector, *Data);
    JumpMove->TimeStamp = 2.f;
    if (!TestTrue(TEXT("The unacknowledged move carries its initiating jump"),
                  !!(JumpMove->GetCompressedFlags() & FSavedMove_Character::FLAG_JumpPressed)))
        return false;
    Data->SavedMoves.Add(GroundMove);
    Data->SavedMoves.Add(JumpMove);
    Character->StopJumping();

    Scene.Move->ClientAdjustPosition_Implementation(1.f, Ground, FVector::ZeroVector,
        static_cast<FMovementBaseInterfaceData*>(nullptr), NAME_None, false, false,
        Walking, TOptional<FRotator>());
    if (!TestTrue(TEXT("The grounded correction was applied and retained the jump move"),
                  Scene.Move->IsMovingOnGround() && Data->bUpdatePosition &&
                  Data->SavedMoves.Num() == 1 && Data->SavedMoves[0] == JumpMove))
        return false;
    if (!TestTrue(TEXT("The initiating move was actually replayed"), Scene.Move->ClientUpdatePositionAfterServerUpdate()))
        return false;
    TestTrue(TEXT("A genuine unacknowledged direct jump still takes off on replay"),
             Scene.Move->IsFalling() && Scene.Move->Velocity.Z > 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRidingPressDuringCorrection, "HorseGame.RideNaqeeb.PressDuringCorrection", RidingFlags)
bool FRidingPressDuringCorrection::RunTest(const FString&)
{
    FRidingWorld Scene;
    Scene.Move->Activate(true);
    const FVector Ground = Scene.Horse->GetActorLocation();
    const uint8 Walking = Scene.Move->PackNetworkMovementMode();
    auto* Data = static_cast<FNetworkPredictionData_Client_Character*>(Scene.Move->GetPredictionData_Client());
    int32 Consumed = 0;
    bool bBuffered = false;
    Scene.Horse->JumpInputConsumed.AddLambda([&](bool Buffered, bool) { ++Consumed; bBuffered = Buffered; });

    // The rider has jumped, and the server has answered only the move before the jump.
    const auto GroundMove = Data->CreateSavedMove();
    GroundMove->SetMoveFor(Scene.Horse, .01f, FVector::ZeroVector, *Data);
    GroundMove->TimeStamp = 1.f;
    Scene.Horse->Jump();
    Scene.Horse->CheckJumpInput(.01f);
    const auto JumpMove = Data->CreateSavedMove();
    JumpMove->SetMoveFor(Scene.Horse, .01f, FVector::ZeroVector, *Data);
    JumpMove->TimeStamp = 2.f;
    Data->SavedMoves.Add(GroundMove);
    Data->SavedMoves.Add(JumpMove);
    Scene.Horse->StopJumping();
    Scene.Horse->SetRole(ROLE_AutonomousProxy);
    Scene.Move->ClientAdjustPosition_Implementation(1.f, Ground, FVector::ZeroVector,
        static_cast<FMovementBaseInterfaceData*>(nullptr), NAME_None, false, false,
        Walking, TOptional<FRotator>());
    if (!TestTrue(TEXT("The correction shows the horse on the ground with its jump still to replay"),
                  Scene.Move->IsMovingOnGround() && Data->bUpdatePosition && Data->SavedMoves.Num() == 1))
        return false;

    // The next press lands in that same frame. The horse is really in the air.
    Scene.Horse->SampleJump(true, true, .01f, true);
    TestTrue(TEXT("The press is sampled after the jump is replayed"), Scene.Move->IsFalling() && !Data->bUpdatePosition);
    TestEqual(TEXT("A press in the air is kept, not spent on the old ground"), Consumed, 0);

    Scene.Horse->SetActorLocation(Ground, false, nullptr, ETeleportType::TeleportPhysics);
    Scene.Move->SetMovementMode(MOVE_Walking);
    Scene.Horse->SampleJump(false, true, .01f, true);
    TestTrue(TEXT("The kept press jumps on landing"), Consumed == 1 && bBuffered && Scene.Horse->bPressedJump);
    Scene.Horse->SampleJump(false, true, .01f, true);
    TestEqual(TEXT("One press makes one jump"), Consumed, 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRidingRepeatedPress, "HorseGame.RideNaqeeb.RepeatedPress", RidingFlags)
bool FRidingRepeatedPress::RunTest(const FString&)
{
    FRidingWorld Scene;
    Scene.Move->Activate(true);
    const FVector Ground = Scene.Horse->GetActorLocation();
    auto* Data = static_cast<FNetworkPredictionData_Client_Character*>(Scene.Move->GetPredictionData_Client());
    auto Land = [&]
    {
        Scene.Horse->SetActorLocation(Ground, false, nullptr, ETeleportType::TeleportPhysics);
        Scene.Move->Velocity = FVector::ZeroVector;
        Scene.Move->SetMovementMode(MOVE_Walking);
        Scene.Horse->ResetJumpState();
    };
    auto Input = [&](uint8 Number)
    {
        Scene.Move->JumpNumber.Current = Number;
        Scene.Horse->ACharacter::Jump();
        Scene.Horse->CheckJumpInput(.01f);
        Scene.Horse->ClearJumpInput(.01f);
        return Scene.Move->IsFalling();
    };
    TestTrue(TEXT("A press jumps"), Input(5));
    Land();
    TestFalse(TEXT("A repeat of it that arrives after landing does not"), Input(5));
    TestTrue(TEXT("The next press does"), Input(6));
    Land();

    // The number survives the trip to the server, and costs nothing without a jump input.
    Scene.Horse->Jump();
    const uint8 Number = Scene.Move->JumpNumber.Current;
    const auto Pressed = Data->CreateSavedMove();
    Pressed->SetMoveFor(Scene.Horse, .01f, FVector::ZeroVector, *Data);
    Scene.Horse->StopJumping();
    const auto Idle = Data->CreateSavedMove();
    Idle->SetMoveFor(Scene.Horse, .01f, FVector::ZeroVector, *Data);
    FRidingNetworkMove Sent, Read;
    for (const auto& Move : {Pressed, Idle})
    {
        Sent.ClientFillNetworkMoveData(*Move.Get(), FCharacterNetworkMoveData::ENetworkMoveType::NewMove);
        FBitWriter Writer(4096, true);
        Sent.Serialize(*Scene.Move, Writer, nullptr, FCharacterNetworkMoveData::ENetworkMoveType::NewMove);
        FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
        TestTrue(TEXT("A move round trips"), Read.Serialize(*Scene.Move, Reader, nullptr, FCharacterNetworkMoveData::ENetworkMoveType::NewMove));
        TestEqual(TEXT("Only a jump input carries its press number"), Read.JumpNumber, Move == Pressed ? Number : uint8(0));
    }

    // The rider lands a moment before the server and jumps. The server, still in the air, refuses.
    // Its correction arrives either for the move before the press or for the press itself.
    for (const float Answered : {1.f, 2.f})
    {
        Land();
        Data->SavedMoves.Empty();
        Scene.Horse->SetRole(ROLE_Authority);
        const auto Before = Data->CreateSavedMove();
        Before->SetMoveFor(Scene.Horse, .01f, FVector::ZeroVector, *Data);
        Before->TimeStamp = 1.f;
        Scene.Horse->SampleJump(true, true, .01f, true);
        Scene.Horse->CheckJumpInput(.01f);
        if (!TestTrue(TEXT("The rider jumped"), Scene.Move->IsFalling()))
            return false;
        const auto Refused = Data->CreateSavedMove();
        Refused->SetMoveFor(Scene.Horse, .01f, FVector::ZeroVector, *Data);
        Refused->TimeStamp = 2.f;
        Data->SavedMoves.Add(Before);
        Data->SavedMoves.Add(Refused);
        Scene.Horse->ClearJumpInput(.01f);
        Scene.Horse->SetRole(ROLE_AutonomousProxy);
        Scene.Move->ClientAdjustPosition_Implementation(Answered, Ground + FVector(0, 0, .5), FVector(0, 0, -100),
            static_cast<FMovementBaseInterfaceData*>(nullptr), NAME_None, false, false,
            uint8(MOVE_Falling), TOptional<FRotator>());
        Scene.Horse->SampleJump(false, true, .01f, true);
        TestFalse(TEXT("The correction takes the jump back"), Scene.Move->Velocity.Z > 0);
        Land();
        Scene.Horse->SampleJump(false, true, .01f, true);
        Scene.Horse->CheckJumpInput(.01f);
        TestTrue(TEXT("The repeated press still jumps"), Scene.Move->IsFalling() && Scene.Move->Velocity.Z > 0);
        Scene.Horse->ClearJumpInput(.01f);
        Land();
        Scene.Horse->SampleJump(false, true, .01f, true);
        Scene.Horse->CheckJumpInput(.01f);
        TestTrue(TEXT("And only once"), Scene.Move->IsMovingOnGround());
        Scene.Horse->ClearJumpInput(.01f);
        Scene.Horse->SampleJump(false, false, 1.f, true);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRidingRejectedDirectJumpCorrection, "HorseGame.RideNaqeeb.RejectedDirectJumpCorrection", RidingFlags)
bool FRidingRejectedDirectJumpCorrection::RunTest(const FString&)
{
    FRidingWorld Scene;
    Scene.Move->Activate(true);
    const FVector Ground = Scene.Horse->GetActorLocation();
    const uint8 Walking = Scene.Move->PackNetworkMovementMode();
    Scene.Horse->SetActorLocation(FVector(0, 0, 1000), false, nullptr, ETeleportType::TeleportPhysics);
    Scene.Move->Velocity.Z = -100;
    Scene.Move->SetMovementMode(MOVE_Falling);
    Scene.Move->CoyoteTimeLeft = 0;
    auto* Data = static_cast<FNetworkPredictionData_Client_Character*>(Scene.Move->GetPredictionData_Client());

    // The first move precedes a fresh direct input. The original prediction is
    // falling outside coyote time, so this press cannot cause local takeoff.
    const auto BeforePress = Data->CreateSavedMove();
    BeforePress->SetMoveFor(Scene.Horse, .01f, FVector::ZeroVector, *Data);
    BeforePress->TimeStamp = 1.f;
    ACharacter* Character = Scene.Horse;
    Character->Jump();
    Character->CheckJumpInput(.01f);
    if (!TestTrue(TEXT("The fresh direct input was rejected in the original falling prediction"),
                  Scene.Move->IsFalling() && Scene.Move->Velocity.Z < 0 && !Scene.Move->CanUseCoyoteJump()))
        return false;
    const auto FreshPress = Data->CreateSavedMove();
    FreshPress->SetMoveFor(Scene.Horse, .01f, FVector::ZeroVector, *Data);
    FreshPress->TimeStamp = 2.f;
    if (!TestTrue(TEXT("The unacknowledged fresh press really carries the jump bit"),
                  !!(FreshPress->GetCompressedFlags() & FSavedMove_Character::FLAG_JumpPressed)))
        return false;
    Data->SavedMoves.Add(BeforePress);
    Data->SavedMoves.Add(FreshPress);
    Character->StopJumping();

    // The authority corrects the time before the press to an eligible grounded
    // state. The fresh unacknowledged input must be re-evaluated there.
    Scene.Move->ClientAdjustPosition_Implementation(1.f, Ground, FVector::ZeroVector,
        static_cast<FMovementBaseInterfaceData*>(nullptr), NAME_None, false, false,
        Walking, TOptional<FRotator>());
    if (!TestTrue(TEXT("The real grounded correction retained the fresh press"),
                  Scene.Move->IsMovingOnGround() && Data->bUpdatePosition &&
                  Data->SavedMoves.Num() == 1 && Data->SavedMoves[0] == FreshPress))
        return false;
    if (!TestTrue(TEXT("The fresh press was actually replayed"), Scene.Move->ClientUpdatePositionAfterServerUpdate()))
        return false;
    TestTrue(TEXT("A fresh direct press can jump when the corrected state makes it eligible"),
             Scene.Move->IsFalling() && Scene.Move->Velocity.Z > 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRidingFreshDirectAfterJumpCorrection, "HorseGame.RideNaqeeb.FreshDirectAfterJumpCorrection", RidingFlags)
bool FRidingFreshDirectAfterJumpCorrection::RunTest(const FString&)
{
    FRidingWorld Scene;
    Scene.Move->Activate(true);
    const FVector Ground = Scene.Horse->GetActorLocation();
    const uint8 Walking = Scene.Move->PackNetworkMovementMode();
    auto* Data = static_cast<FNetworkPredictionData_Client_Character*>(Scene.Move->GetPredictionData_Client());

    ACharacter* Character = Scene.Horse;
    Character->Jump();
    Character->CheckJumpInput(.01f);
    if (!TestTrue(TEXT("The first direct request took off"), Scene.Move->IsFalling() && Scene.Move->Velocity.Z > 0))
        return false;
    const auto Initial = Data->CreateSavedMove();
    Initial->SetMoveFor(Scene.Horse, .01f, FVector::ZeroVector, *Data);
    Initial->TimeStamp = 1.f;

    // A discrete tap can arrive without a release from a one-shot caller.
    Character->ClearJumpInput(.01f);
    Scene.Horse->JumpOnce();
    Character->CheckJumpInput(.01f);
    if (!TestTrue(TEXT("The second direct request was rejected while airborne"),
                  Scene.Move->IsFalling() && !Character->bWasJumping && Character->JumpCurrentCount == 1))
        return false;
    const auto FreshPress = Data->CreateSavedMove();
    FreshPress->SetMoveFor(Scene.Horse, .01f, FVector::ZeroVector, *Data);
    FreshPress->TimeStamp = 2.f;
    if (!TestTrue(TEXT("The second direct request carries a jump flag"),
                  !!(FreshPress->GetCompressedFlags() & FSavedMove_Character::FLAG_JumpPressed)))
        return false;
    Data->SavedMoves.Add(Initial);
    Data->SavedMoves.Add(FreshPress);
    Character->StopJumping();

    Scene.Move->ClientAdjustPosition_Implementation(1.f, Ground, FVector::ZeroVector,
        static_cast<FMovementBaseInterfaceData*>(nullptr), NAME_None, false, false,
        Walking, TOptional<FRotator>());
    if (!TestTrue(TEXT("The grounded correction retained only the second direct request"),
                  Scene.Move->IsMovingOnGround() && Data->bUpdatePosition &&
                  Data->SavedMoves.Num() == 1 && Data->SavedMoves[0] == FreshPress))
        return false;
    if (!TestTrue(TEXT("The second direct request was actually replayed"), Scene.Move->ClientUpdatePositionAfterServerUpdate()))
        return false;
    TestTrue(TEXT("A fresh direct request can jump after an earlier correction lands the horse"),
             Scene.Move->IsFalling() && Scene.Move->Velocity.Z > 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRidingHeldDirectJumpCorrection, "HorseGame.RideNaqeeb.HeldDirectJumpCorrection", RidingFlags)
bool FRidingHeldDirectJumpCorrection::RunTest(const FString&)
{
    FRidingWorld Scene;
    Scene.Move->Activate(true);
    const FVector Ground = Scene.Horse->GetActorLocation();
    const uint8 Walking = Scene.Move->PackNetworkMovementMode();
    auto* Data = static_cast<FNetworkPredictionData_Client_Character*>(Scene.Move->GetPredictionData_Client());

    // Existing direct callers may keep calling Jump() on consecutive frames
    // while holding an input. The second call below represents that same held
    // input. UE clearing bPressedJump each frame is not a physical release.
    ACharacter* Character = Scene.Horse;
    Character->Jump();
    Character->CheckJumpInput(.01f);
    if (!TestTrue(TEXT("The held input really initiated the original takeoff"),
                  Scene.Move->IsFalling() && Scene.Move->Velocity.Z > 0))
        return false;
    const auto Initial = Data->CreateSavedMove();
    Initial->SetMoveFor(Scene.Horse, .01f, FVector::ZeroVector, *Data);
    Initial->TimeStamp = 1.f;
    Character->ClearJumpInput(.01f);
    if (!TestFalse(TEXT("The engine cleared the input bit between held frames"), Character->bPressedJump))
        return false;
    Character->Jump();
    Character->CheckJumpInput(.01f);
    if (!TestTrue(TEXT("The next held call did not start a second local takeoff"),
                  Scene.Move->IsFalling() && !Character->bWasJumping && Character->JumpCurrentCount == 1))
        return false;
    const auto Held = Data->CreateSavedMove();
    Held->SetMoveFor(Scene.Horse, .01f, FVector::ZeroVector, *Data);
    Held->TimeStamp = 2.f;
    if (!TestTrue(TEXT("The unacknowledged held move carries the jump bit"),
                  !!(Held->GetCompressedFlags() & FSavedMove_Character::FLAG_JumpPressed)))
        return false;
    Data->SavedMoves.Add(Initial);
    Data->SavedMoves.Add(Held);
    Character->StopJumping();

    Scene.Move->ClientAdjustPosition_Implementation(1.f, Ground, FVector::ZeroVector,
        static_cast<FMovementBaseInterfaceData*>(nullptr), NAME_None, false, false,
        Walking, TOptional<FRotator>());
    if (!TestTrue(TEXT("The real early-landing correction retained the held move"),
                  Scene.Move->IsMovingOnGround() && Data->bUpdatePosition &&
                  Data->SavedMoves.Num() == 1 && Data->SavedMoves[0] == Held))
        return false;
    if (!TestTrue(TEXT("The held move was actually replayed"), Scene.Move->ClientUpdatePositionAfterServerUpdate()))
        return false;
    TestTrue(TEXT("A held direct input cannot replay as a second takeoff"),
             Scene.Move->IsMovingOnGround() && Scene.Horse->GetActorLocation().Z <= Ground.Z + .1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRidingGround, "HorseGame.RideNaqeeb.Ground", RidingFlags)
bool FRidingGround::RunTest(const FString&)
{
    FRidingWorld Scene;
    for (uint8 Gait = 0; Gait < 4; ++Gait)
        for (int8 Steering : {-1, 0, 1})
        {
            Scene.Horse->RequestGait(EHorseGait(Gait));
            Scene.Move->Steering = Steering;
            auto* Data = static_cast<FNetworkPredictionData_Client_Character*>(Scene.Move->GetPredictionData_Client());
            const auto Saved = Data->CreateSavedMove();
            Saved->SetMoveFor(Scene.Horse, .01f, FVector::ForwardVector, *Data);
            Scene.Horse->RequestGait(EHorseGait::Walk);
            Scene.Move->Steering = 0;
            Scene.Move->UpdateFromCompressedFlags(Saved->GetCompressedFlags());
            TestTrue(TEXT("Gait and steering survive move replay"), uint8(Scene.Horse->Gait) == Gait &&
                Scene.Move->Steering == Steering && Scene.Move->MaxWalkSpeed == AHorseRunner::GaitSpeed(EHorseGait(Gait)));
        }
    for (int32 Turn : {0, -1, 1})
    {
        double Worst = 0;
        const FVector Reference = Scene.Ride(240, Turn, false);
        AddInfo(FString::Printf(TEXT("Steer %d: %s"), Turn, *Reference.ToString()));
        // A hard turn costs speed. A straight run does not.
        TestTrue(FString::Printf(TEXT("Rides at speed: %.0f"), Scene.Move->Velocity.Size2D()), Scene.Move->Velocity.Size2D() > (Turn ? 480 : 760));
        TestTrue(FString::Printf(TEXT("Completes the turn or straight run: %s"), *Reference.ToString()),
                 Turn ? Reference.Y * Turn > 100 && FVector2D(Reference).Size() < 500 : Reference.X > 1250);
        for (int32 Rate = 10; Rate <= 240; ++Rate)
            for (bool Hitch : {false, true})
            {
                const FVector End = Scene.Ride(Rate, Turn, Hitch);
                Worst = FMath::Max(Worst, FVector::Dist(End, Reference));
                if (FVector::Dist(End, Reference) > 2)
                    AddError(FString::Printf(TEXT("%d FPS steer %d hitch %d: %s vs %s"), Rate, Turn, Hitch,
                                             *End.ToString(), *Reference.ToString()));
            }
        AddInfo(FString::Printf(TEXT("Worst endpoint error %.4f cm"), Worst));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRidingBody, "HorseGame.RideNaqeeb.BodyAndEdges", RidingFlags)
bool FRidingBody::RunTest(const FString&)
{
    FRidingWorld Scene;
    AStaticMeshActor* Grove = Scene.World->SpawnActor<AStaticMeshActor>();
    auto* Rocks = Grove->GetStaticMeshComponent();
    Rocks->SetMobility(EComponentMobility::Movable);
    Rocks->UnregisterComponent();
    Rocks->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Features/PineValley/Grove.Grove")));
#if WITH_EDITOR
    FStaticMeshCompilingManager::Get().FinishCompilation({Rocks->GetStaticMesh()});
#endif
    Rocks->RegisterComponent();
    Rocks->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    PineValley::InstallCollision(*Scene.World);
    TestTrue(TEXT("Grove has a physics state"), Rocks->IsPhysicsStateCreated());
    // Query the imported triangle batch, not just its configured channel flags.
    for (auto Channel : {ECC_Pawn, ECC_Camera})
    {
        int32 RockHits = 0;
        for (int32 Y = 400; Y < 4400; Y += 20)
        {
            FHitResult Hit;
            Scene.World->LineTraceSingleByChannel(Hit, {-420, double(Y), 10}, {0, double(Y), 10},
                Channel, FCollisionQueryParams(SCENE_QUERY_STAT(VerifyGrove), true, Scene.Horse));
            RockHits += Hit.GetComponent() == Rocks;
        }
        TestTrue(TEXT("Stream boulders block body and camera"), RockHits > 0);
    }
    Rocks->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Scene.Box({500, 0, 150}, {5, 600, 150});
    Scene.Box({0, 500, 150}, {600, 5, 150});
    for (int32 Rate = 2; Rate <= 240; Rate = Rate == 2 ? 10 : Rate + 1)
        for (double Yaw : {0., 15., 45., 75., 90.})
        {
            Scene.Reset({0, 0, 90.15}, Yaw);
            const FVector Direction = Scene.Horse->GetActorForwardVector();
            for (int32 I = 0; I < Rate; ++I)
                Scene.Move->MoveUpdatedComponent(Direction * (772. / Rate), Scene.Horse->GetActorQuat(), true);
            const FVector At = Scene.Horse->GetActorLocation();
            TestTrue(TEXT("Approached the corner"), At.Size2D() > 300);
            for (double Sign : {-1., 1.})
            {
                const FVector End = At + Direction * 143 + Scene.Horse->GetActorRightVector() * Sign * 35;
                TestTrue(TEXT("Muzzle and shoulders on safe side"), End.X < 495 && End.Y < 495);
            }
        }
    Scene.Reset({0, 0, 90.15}, 0);
    Scene.Move->MoveUpdatedComponent(FVector(500, 0, 0), FQuat::Identity, true);
    Scene.Move->Steering = -1;
    for (int32 I = 0; I < 45; ++I)
    {
        Scene.Horse->AddMovementInput(Scene.Horse->GetActorForwardVector());
        Scene.Move->TickComponent(1.f / 60, LEVELTICK_All, &Scene.Move->PrimaryComponentTick);
        const FVector Nose = Scene.Horse->GetActorLocation() + Scene.Horse->GetActorForwardVector() * 143;
        TestTrue(TEXT("Turn without penetrating wall"), Nose.X < 495);
    }
    TestTrue(TEXT("Can turn back out after a head-on stop"), Scene.Horse->GetActorLocation().X < 300);
    for (FVector Edge : {FVector(-7100, 0, 0), FVector(6300, 0, 0), FVector(0, -6500, 0), FVector(0, 6500, 0)})
    {
        const FVector Direction = Edge.GetSafeNormal();
        Scene.Reset(Edge - Direction * 300 + FVector(0, 0, 180), Direction.Rotation().Yaw);
        Scene.Move->MoveUpdatedComponent(Direction * 386, Scene.Horse->GetActorQuat(), true);
        const double Gap = (Edge - Scene.Horse->GetActorLocation()).Dot(Direction);
        TestTrue(TEXT("Airborne 500 ms sweep at world edge"), Gap >= 143 && Gap < 160);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRidingCamera, "HorseGame.RideNaqeeb.CameraClearance", RidingFlags)
bool FRidingCamera::RunTest(const FString&)
{
    FRidingWorld Scene;
    Scene.World->GetSubsystem<URideNaqeebFeature>()->HorseReady(*Scene.Horse);
    auto* Boom = Scene.Horse->GetBoom();
    Scene.Box({0, 0, 200}, {300, 300, 200});
    Riding::FFollow State;
    for (int32 Rate = 2; Rate <= 240; Rate = Rate == 2 ? 10 : Rate + 1)
        for (int32 Yaw = -180; Yaw < 180; Yaw += 5)
            for (double Side : {0., 260., 320., 400.})
            {
                Scene.Reset({-470, Side, 90}, Yaw);
                State.Offset = FVector(100, -60, 0);
                State.AllowLead = true;
                Scene.Move->Velocity = Scene.Horse->GetActorRightVector() * 772;
                State.Lead = Scene.Horse->GetActorRightVector() * 60;
                UNaqeebMesh::PositionCamera(*Scene.Horse, State, -10, 1.f / Rate);
                Boom->TickComponent(1.f / Rate, LEVELTICK_All, &Boom->PrimaryComponentTick);
                const FTransform Socket = Boom->GetSocketTransform(USpringArmComponent::SocketName);
                const FBox Solid(FVector(-300, -300, 0), FVector(300, 300, 400));
                TestTrue(TEXT("Camera outside cabin"), !Solid.IsInside(Socket.GetLocation()));
                for (double X : {-1., 1.})
                    for (double Y : {-1., 1.})
                        TestTrue(TEXT("Ultrawide 99 degree near plane outside cabin"),
                                 !Solid.IsInside(Socket.TransformPosition(FVector(10, X * 15.4, Y * 6.6))));
            }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRideCameraTeleport, "HorseGame.RideNaqeeb.CameraTeleport", RidingFlags)
bool FRideCameraTeleport::RunTest(const FString&)
{
    FRidingWorld Scene;
    Scene.World->GetSubsystem<URideNaqeebFeature>()->HorseReady(*Scene.Horse);
    auto* Mesh = Scene.Horse->FindComponentByClass<UNaqeebMesh>();
    if (!TestNotNull(TEXT("Camera mesh"), Mesh))
        return false;
    const FVector Start = Scene.Horse->GetActorLocation();
    Mesh->Follow.Step(Start, 0, 1.f / 60, false);
    Mesh->Follow.Step(Start, 0, 1.f / 60, false);
    Mesh->Follow.UpdateLead(FVector(0, 772, 0), FVector::ForwardVector, 1, true);
    TestTrue(TEXT("Lead exists before teleport"), Mesh->Follow.Lead.Size() > 50);
    Scene.Move->Activate(true);
    auto* Data = static_cast<FNetworkPredictionData_Client_Character*>(Scene.Move->GetPredictionData_Client());
    const auto Saved = Data->CreateSavedMove();
    Saved->SetMoveFor(Scene.Horse, .01f, FVector::ZeroVector, *Data);
    Saved->TimeStamp = 1.f;
    Data->SavedMoves.Add(Saved);
    Scene.Move->ClientAdjustPosition_Implementation(1.f, Start + FVector(2, 0, 0), FVector::ZeroVector,
        static_cast<FMovementBaseInterfaceData*>(nullptr), NAME_None, false, false,
        Scene.Move->PackNetworkMovementMode(), TOptional<FRotator>());
    TestTrue(TEXT("Correction moved the horse"), Data->bUpdatePosition && Scene.Horse->GetActorLocation().Equals(Start + FVector(2, 0, 0), .01));
    TestFalse(TEXT("Small corrections preserve chase smoothing"), Mesh->Follow.Teleported);
    Scene.Horse->SetActorLocation(Start + FVector(60, 0, 0), false, nullptr, ETeleportType::TeleportPhysics);
    TestTrue(TEXT("Root reports a short teleport"), Mesh->Follow.Teleported);
    TestTrue(TEXT("Short teleport causes a cut"), Mesh->Follow.Step(Scene.Horse->GetActorLocation(), 0, 1.f / 60, false));
    TestTrue(TEXT("No stale lead after teleport"), Mesh->Follow.Lead.IsZero());
    Scene.Horse->SetActorLocation(Start + FVector(61, 0, 0));
    TestFalse(TEXT("Ordinary movement is not a teleport"), Mesh->Follow.Teleported);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRidingOrder, "HorseGame.RideNaqeeb.TickOrder", RidingFlags)
bool FRidingOrder::RunTest(const FString&)
{
    FRidingWorld Scene;
    Scene.Horse->DispatchBeginPlay();
    auto* Mesh = Scene.Horse->FindComponentByClass<UNaqeebMesh>();
    if (!TestNotNull(TEXT("Animated horse"), Mesh))
        return false;
    auto Depends = [](FTickFunction& Tick, UObject* Object)
    {
        return Tick.GetPrerequisites().ContainsByPredicate(
            [Object](const FTickPrerequisite& P) { return P.PrerequisiteObject.Get() == Object; });
    };
    auto* Boom = Scene.Horse->GetBoom();
    TestTrue(TEXT("Input before movement"), Depends(Scene.Move->PrimaryComponentTick, Scene.Horse));
    TestFalse(TEXT("No inverse dependency"), Depends(Scene.Horse->PrimaryActorTick, Scene.Move));
    TestTrue(TEXT("Movement before pose"), Depends(Mesh->PrimaryComponentTick, Scene.Move));
    TestTrue(TEXT("Pose before camera"), Depends(Boom->PrimaryComponentTick, Mesh));
    Riding::FFollow State;
    for (float Dip : {-10.f, -4.f, 0.f})
    {
        UNaqeebMesh::PositionCamera(*Scene.Horse, State, Dip, .01f);
        TestTrue(TEXT("Post-follow impulse"), FMath::Abs(Boom->GetComponentQuat().RotateVector(Boom->SocketOffset).Z - Dip) < .001);
        TestEqual(TEXT("Stable pivot"), Boom->TargetOffset.Z, 38.);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRideAirPath, "HorseGame.RideNaqeeb.AirPath", RidingFlags)
bool FRideAirPath::RunTest(const FString&)
{
    for (int Turn : {0, 1, -1})
    {
        FVector Reference;
        double Yaw = 0, Worst = 0;
        for (int Rate : {240, 144, 120, 100, 80, 60, 30, 10, 2})
        {
            FRidingWorld S;
            S.Move->Steering = Turn;
            S.Move->Velocity = FVector(772, 0, 0);
            S.Horse->Jump();
            for (int I = 0; I < Rate * 2; ++I)
            {
                if (I == 1)
                    S.Horse->StopJumping();
                S.Horse->AddMovementInput(S.Horse->GetActorForwardVector().RotateAngleAxis(45. * Turn, FVector::UpVector));
                S.Move->TickComponent(1.f / Rate, LEVELTICK_All, &S.Move->PrimaryComponentTick);
                if (!I)
                    TestTrue(TEXT("Jump leaves the ground even during a hitch"), S.Move->IsFalling() && S.Horse->GetActorLocation().Z > 90.15);
            }
            const FVector End = S.Horse->GetActorLocation();
            if (Rate == 240)
            {
                Reference = End;
                Yaw = S.Horse->GetActorRotation().Yaw;
                TestTrue(TEXT("Reference travels and steers"), Turn ? Turn * End.Y > 100 : End.X > 1543);
            }
            const double Error = FVector::Dist(End, Reference);
            const double TurnError = FMath::Abs(FMath::FindDeltaAngleDegrees(Yaw, S.Horse->GetActorRotation().Yaw));
            Worst = FMath::Max(Worst, Error);
            if (Error > 2 || TurnError > .5 || !S.Move->IsMovingOnGround())
                AddError(FString::Printf(TEXT("Jump %d Hz steer %d: %.3f cm and %.3f degrees from 240 Hz"), Rate, Turn, Error, TurnError));
        }
        AddInfo(FString::Printf(TEXT("Jump steer %d worst endpoint error %.4f cm"), Turn, Worst));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRideAirControl, "HorseGame.RideNaqeeb.AirControl", RidingFlags)
bool FRideAirControl::RunTest(const FString&)
{
    struct FFlight
    {
        FVector AtRelease, VelocityAtRelease, AtEnd, VelocityAtEnd;
        bool bAirborne = false;
    };
    auto Fly = [](int32 Rate, float InitialSpeed, const FVector& Direction)
    {
        FRidingWorld Scene;
        Scene.Move->Velocity = FVector(InitialSpeed, 0, 0);
        Scene.Horse->Jump();
        FFlight Result;
        // Steer for 0.2 seconds, then release for 0.4 seconds. The horse is
        // still airborne at both samples, before ground friction can intervene.
        for (int32 Frame = 0; Frame < Rate * 3 / 5; ++Frame)
        {
            if (Frame < Rate / 5)
                Scene.Horse->AddMovementInput(Direction);
            Scene.Move->TickComponent(1.f / Rate, LEVELTICK_All, &Scene.Move->PrimaryComponentTick);
            if (!Frame)
                Scene.Horse->StopJumping();
            if (Frame + 1 == Rate / 5)
            {
                Result.AtRelease = Scene.Horse->GetActorLocation();
                Result.VelocityAtRelease = Scene.Move->Velocity;
            }
        }
        Result.AtEnd = Scene.Horse->GetActorLocation();
        Result.VelocityAtEnd = Scene.Move->Velocity;
        Result.bAirborne = Scene.Move->IsFalling();
        return Result;
    };

    for (const float Speed : {0.f, 700.f})
    {
        const FFlight Reference = Fly(240, Speed, FVector::RightVector);
        for (const int32 Rate : {30, 60, 120, 240})
        {
            const FFlight Neutral = Fly(Rate, Speed, FVector::ZeroVector);
            const FFlight Right = Fly(Rate, Speed, FVector::RightVector);
            const FFlight Left = Fly(Rate, Speed, -FVector::RightVector);
            TestTrue(TEXT("All samples are airborne"), Neutral.bAirborne && Right.bAirborne && Left.bAirborne);
            TestTrue(TEXT("Air steering changes the trajectory in the requested direction"),
                Right.AtEnd.Y - Neutral.AtEnd.Y > 20 && Left.AtEnd.Y - Neutral.AtEnd.Y < -20);
            TestTrue(TEXT("Midair correction remains bounded"),
                FMath::Abs(Right.AtEnd.Y - Neutral.AtEnd.Y) < 60 && FMath::Abs(Left.AtEnd.Y - Neutral.AtEnd.Y) < 60);
            TestEqual(TEXT("Lateral momentum survives release"), Right.VelocityAtEnd.Y, Right.VelocityAtRelease.Y, 1.0);
            TestEqual(TEXT("Release keeps the horse travelling sideways"),
                Right.AtEnd.Y - Right.AtRelease.Y, Right.VelocityAtRelease.Y * .4, 1.0);
            TestEqual(TEXT("Air steering preserves forward momentum"), Right.VelocityAtEnd.X, Neutral.VelocityAtEnd.X, 1.0);
            TestEqual(TEXT("Air steering agrees across frame rates"), Right.AtEnd.Y, Reference.AtEnd.Y, 1.0);
        }
    }
    const FFlight Neutral = Fly(60, 700, FVector::ZeroVector);
    const FFlight Reverse = Fly(60, 700, -FVector::ForwardVector);
    TestTrue(TEXT("Reverse input can reduce, but not instantly cancel, takeoff momentum"),
        Reverse.VelocityAtEnd.X < Neutral.VelocityAtEnd.X - 20 && Reverse.VelocityAtEnd.X > 600);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRideWall, "HorseGame.RideNaqeeb.WallDescent", RidingFlags)
bool FRideWall::RunTest(const FString&)
{
    for (int Rate : {30, 144, 240})
    {
        FRidingWorld S;
        S.Box({500, 0, 180}, {5, 600, 180});
        S.Move->Velocity = FVector(772, 0, 0);
        S.Horse->Jump();
        double Peak = 0, Closest = 0;
        for (int I = 0; I < 3 * Rate; ++I)
        {
            if (I == 1)
                S.Horse->StopJumping();
            if (I < 2 * Rate)
                S.Horse->AddMovementInput(FVector::ForwardVector);
            S.Move->TickComponent(1.f / Rate, LEVELTICK_All, &S.Move->PrimaryComponentTick);
            const FVector At = S.Horse->GetActorLocation();
            Peak = FMath::Max(Peak, At.Z);
            Closest = FMath::Max(Closest, At.X);
            if ((I + 1) % Rate == 0)
                TestTrue(TEXT("Wall allows descent and landing even with forward held"),
                         S.Move->IsMovingOnGround() && At.Z < 91 && S.Move->Velocity.IsNearlyZero());
        }
        TestTrue(TEXT("Jump reaches wall without crossing"), Peak > 175 && Closest > 338 && Closest <= 339.01);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRideBodySweep, "HorseGame.RideNaqeeb.BodySweep", RidingFlags)
bool FRideBodySweep::RunTest(const FString&)
{
    for (int Rate : {30, 144, 240})
    {
        FRidingWorld S;
        S.Box({500, 0, 150}, {5, 600, 150});
        S.Move->MoveUpdatedComponent({500, 0, 0}, FQuat::Identity, true);
        S.Move->Steering = 1;
        double Furthest = 0;
        for (int I = 0; I < Rate; ++I)
        {
            S.Horse->AddMovementInput(S.Horse->GetActorForwardVector());
            S.Move->TickComponent(1.f / Rate, LEVELTICK_All, &S.Move->PrimaryComponentTick);
            Furthest = FMath::Max(Furthest, S.Horse->GetActorLocation().X +
                horse::reachAlong(S.Horse->GetActorForwardVector().X, S.Horse->GetActorRightVector().X));
        }
        TestTrue(TEXT("Whole torso clears the wall while pivoting"), Furthest <= 495.01);
        TestTrue(TEXT("Can still steer away"), S.Horse->GetActorLocation().X < 300);

        for (bool Boost : {false, true})
        {
            FRidingWorld Beam;
            Beam.Box({120, 0, 240}, {5, 80, 1});
            if (Boost)
            {
                Beam.Move->SetMovementMode(MOVE_Falling);
                Beam.Move->Velocity = FVector(0, 0, FMath::Sqrt(2. * 980 * 200));
            }
            else
                Beam.Horse->Jump();
            double Top = 0;
            for (int I = 0; I < 2 * Rate; ++I)
            {
                if (I == 1)
                    Beam.Horse->StopJumping();
                Beam.Move->TickComponent(1.f / Rate, LEVELTICK_All, &Beam.Move->PrimaryComponentTick);
                Top = FMath::Max(Top, Beam.Horse->GetActorLocation().Z + 112);
            }
            TestTrue(TEXT("Vertical torso sweep stops under the beam and returns to ground"),
                     Top > 235 && Top <= 239.01 && Beam.Move->IsMovingOnGround());
        }
    }
    FRidingWorld Post;
    Post.Box({130, 54, 130}, {1, 1, 40});
    Post.Move->MoveUpdatedComponent(FVector::ZeroVector, FRotator(0, 45, 0).Quaternion(), true);
    TestTrue(TEXT("Clear endpoints cannot skip a post inside the arc"), Post.Horse->GetActorRotation().Yaw < 10);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRideObstruction, "HorseGame.RideNaqeeb.Obstruction", RidingFlags)
bool FRideObstruction::RunTest(const FString&)
{
    for (bool Reduced : {false, true})
    for (int Rate : {30, 144, 240})
    {
        FRidingWorld S;
        S.World->GetSubsystem<URideNaqeebFeature>()->HorseReady(*S.Horse);
        auto* Boom = S.Horse->GetBoom();
        // Too wide to lean round until he nears its edge.
        S.Box({-190, -300, 200}, {5, 400, 200});
        Riding::FFollow F;
        FVector Previous;
        double MaxStep = 0;
        float Minimum = 1;
        bool Clear = true;
        for (int I = 0; I <= 2 * Rate; ++I)
        {
            S.Reset({0, 300. * I / Rate - 200, 90}, -28);
            F.Step(S.Horse->GetActorLocation(), -28, 1.f / Rate, Reduced);
            UNaqeebMesh::PositionCamera(*S.Horse, F, 0, 1.f / Rate);
            Boom->TickComponent(1.f / Rate, LEVELTICK_All, &Boom->PrimaryComponentTick);
            const FVector Eye = Boom->GetSocketLocation(USpringArmComponent::SocketName);
            if (I)
                MaxStep = FMath::Max(MaxStep, FVector::Dist(Eye, Previous));
            Minimum = FMath::Min(Minimum, F.Reach);
            Previous = Eye;
            Clear &= !S.World->OverlapBlockingTestByChannel(Eye, FQuat::Identity, ECC_Camera,
                FCollisionShape::MakeSphere(20), FCollisionQueryParams(SCENE_QUERY_STAT(CameraEdge), true, S.Horse));
        }
        AddInfo(FString::Printf(TEXT("Edge %d Hz reduced %d max step %.3f cm"), Rate, Reduced, MaxStep));
        if (MaxStep * Rate > 2600 || Minimum > .33f || F.Reach < .98f || !Clear)
            AddError(FString::Printf(TEXT("%d Hz reduced %d: max step %.2f, reach %.3f to %.3f, clear %d"),
                Rate, Reduced, MaxStep, Minimum, F.Reach, Clear));
    }
    FRidingWorld S;
    S.World->GetSubsystem<URideNaqeebFeature>()->HorseReady(*S.Horse);
    auto* Box = NewObject<UBoxComponent>(S.World->GetWorldSettings());
    Box->InitBoxExtent({50, 50, 50});
    Box->SetWorldLocation({0, 0, 128});
    Box->SetCollisionResponseToAllChannels(ECR_Ignore);
    Box->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
    Box->RegisterComponent();
    Riding::FFollow F;
    auto* Boom = S.Horse->GetBoom();
    UNaqeebMesh::PositionCamera(*S.Horse, F, 0, 1.f / 60);
    Boom->TickComponent(1.f / 60, LEVELTICK_All, &Boom->PrimaryComponentTick);
    const FVector Eye = Boom->GetSocketLocation(USpringArmComponent::SocketName);
    TestFalse(TEXT("Near plane escapes an embedded pivot"), Box->Bounds.GetBox().ExpandBy(20).IsInside(Eye));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRideLean, "HorseGame.RideNaqeeb.LeanCamera", RidingFlags)
bool FRideLean::RunTest(const FString&)
{
    // Galloping past trees that stand in the way of the chase view, the eye leans round
    // them. It never ends up inside the horse, never in the tree, and settles back after.
    for (const double Aside : {-150., 0., 150.})
    for (int Rate : {30, 60, 144})
    {
        FRidingWorld S;
        S.World->GetSubsystem<URideNaqeebFeature>()->HorseReady(*S.Horse);
        auto* Boom = S.Horse->GetBoom();
        // A trunk just off his path, and boughs spread over him.
        S.Box({600, Aside + 240, 200}, {25, 25, 200});
        S.Box({600, Aside, 330}, {190, 190, 40});
        Riding::FFollow F;
        double Nearest = 1e9, MaxStep = 0;
        bool bClear = true;
        FVector Previous;
        for (int I = 0; I <= 4 * Rate; ++I)
        {
            S.Reset({772. * I / Rate - 800, 0, 90}, 0);
            F.Step(S.Horse->GetActorLocation(), 0, 1.f / Rate, false);
            Boom->SetRelativeRotation(FRotator(-16, 0, 0));
            S.Horse->GetCharacterMovement()->Velocity = FVector(772, 0, 0);
            UNaqeebMesh::PositionCamera(*S.Horse, F, 0, 1.f / Rate);
            Boom->TickComponent(1.f / Rate, LEVELTICK_All, &Boom->PrimaryComponentTick);
            const FVector Eye = Boom->GetSocketLocation(USpringArmComponent::SocketName), Body = S.Horse->GetActorLocation();
            const FVector Out = (Eye - Body) / FVector(130, 45, 100); // his trunk, in ellipsoid radii
            Nearest = FMath::Min(Nearest, Out.Size());
            if (I)
                MaxStep = FMath::Max(MaxStep, FVector::Dist(Eye, Previous));
            Previous = Eye;
            bClear &= !S.World->OverlapBlockingTestByChannel(Eye, FQuat::Identity, ECC_Camera, FCollisionShape::MakeSphere(20),
                FCollisionQueryParams(SCENE_QUERY_STAT(CameraLean), true, S.Horse));
        }
        const FString What = FString::Printf(TEXT("%d Hz, tree %.0f aside: nearest %.2f body radii, fastest %.0f cm/s, lean %s after"),
            Rate, Aside, Nearest, MaxStep * Rate, *F.Lean.ToString());
        AddInfo(What);
        if (Nearest < 1.1 || !bClear || F.Lean.Size() > 2.5 || MaxStep * Rate > 5000 || F.Reach < .98f)
            AddError(What);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRideLookUp, "HorseGame.RideNaqeeb.LookUpCamera", RidingFlags)
bool FRideLookUp::RunTest(const FString&)
{
    FRidingWorld S;
    S.World->GetSubsystem<URideNaqeebFeature>()->HorseReady(*S.Horse);
    S.Horse->RidingInput.Mouse = true;
    S.Horse->RidingInput.Pitch = 30;
    S.Horse->RidingInput.Distance = 570;
    auto* Boom = S.Horse->GetBoom();
    Riding::FFollow Follow;
    for (int32 I = 0; I < 60; ++I)
    {
        UNaqeebMesh::PositionCamera(*S.Horse, Follow, 0, 1.f / 60);
        Boom->TickComponent(1.f / 60, LEVELTICK_All, &Boom->PrimaryComponentTick);
    }
    const FVector Eye = Boom->GetSocketLocation(USpringArmComponent::SocketName);
    AddInfo(FString::Printf(TEXT("Look-up camera %s, lift %.2f, reach %.2f"), *Eye.ToString(), Follow.CameraLift, Follow.Reach));
    TestTrue(TEXT("Looking up keeps the camera clear of the ground"), Eye.Z > 25);
    TestTrue(TEXT("Looking up retains space behind the horse"), FVector::Dist2D(Eye, S.Horse->GetActorLocation()) > 250);
    S.Box({0, 0, 260}, {1000, 1000, 10});
    for (int32 I = 0; I < 60; ++I)
    {
        UNaqeebMesh::PositionCamera(*S.Horse, Follow, 0, 1.f / 60);
        Boom->TickComponent(1.f / 60, LEVELTICK_All, &Boom->PrimaryComponentTick);
    }
    const FVector UnderRoof = Boom->GetSocketLocation(USpringArmComponent::SocketName);
    FCollisionQueryParams Query(SCENE_QUERY_STAT(LookUpCameraTest), true, S.Horse);
    TestTrue(TEXT("Pivot lift stays below an overhead obstacle"), UnderRoof.Z < 240);
    TestFalse(TEXT("Camera remains outside the ground and roof"), S.World->OverlapBlockingTestByChannel(
        UnderRoof, FQuat::Identity, ECC_Camera, FCollisionShape::MakeSphere(Boom->ProbeSize - 2), Query));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRideLandingWindow, "HorseGame.RideNaqeeb.LandingWindow", RidingFlags)
bool FRideLandingWindow::RunTest(const FString&)
{
    {
        FRidingJumpBuffer Buffer;
        TestFalse(TEXT("Airborne press waits for landing"), Buffer.Consume(true, false, .01f));
        TestFalse(TEXT("Suppressed input cancels a queued jump"), Buffer.Consume(false, false, .01f, false));
        TestFalse(TEXT("Cancelled jump does not fire when controls return"), Buffer.Consume(false, true, .01f));
        TestTrue(TEXT("A new press works after controls return"), Buffer.Consume(true, true, .01f));
    }
    for (bool Hitch : {false, true})
    {
        FRidingWorld S;
        FRidingJumpBuffer Buffer;
        auto Tick = [&](float Dt) { S.Move->TickComponent(Dt, LEVELTICK_All, &S.Move->PrimaryComponentTick); };
        S.Horse->Jump();
        Tick(.01f);
        S.Horse->StopJumping();
        for (int I = 1; I < 65; ++I)
            Tick(.01f);
        TestTrue(TEXT("Still airborne at 650 ms"), S.Move->IsFalling());
        const int Steps = Hitch ? 1 : 25;
        for (int I = 0; I < Steps; ++I)
        {
            const float Dt = .25f / Steps;
            TestFalse(TEXT("Press more than 150 ms before landing expires"), Buffer.Consume(I == 0, S.Move->IsMovingOnGround(), Dt));
            Tick(Dt);
        }
        TestTrue(TEXT("Landed by 900 ms"), S.Move->IsMovingOnGround());
        TestFalse(TEXT("No delayed re-jump after touchdown"), Buffer.Consume(false, true, .01f));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRideLaunchHitch, "HorseGame.RideNaqeeb.LaunchHitch", RidingFlags)
bool FRideLaunchHitch::RunTest(const FString&)
{
    FRidingWorld S;
    S.Horse->DispatchBeginPlay();
    auto* Mesh = S.Horse->FindComponentByClass<UNaqeebMesh>();
    if (!TestNotNull(TEXT("Animated horse"), Mesh))
        return false;
    auto Tick = [&](float Dt)
    {
        S.Move->TickComponent(Dt, LEVELTICK_All, &S.Move->PrimaryComponentTick);
        Mesh->TickComponent(Dt, LEVELTICK_All, &Mesh->PrimaryComponentTick);
    };
    Tick(.01f);
    S.Horse->Jump();
    Tick(.5f);
    TestTrue(TEXT("First airborne sample already descending"), S.Move->IsFalling() && S.Move->Velocity.Z < 0);
    TestTrue(TEXT("Launch stretch survives the hitch"), Mesh->GetRelativeScale3D().Z > 1.02);
    S.Horse->StopJumping();
    Tick(.5f);
    TestTrue(TEXT("Landing reads too"), !S.Move->IsFalling() && Mesh->GetRelativeScale3D().Z < .99);
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMouseRiding, "HorseGame.RideNaqeeb.Mouse", RidingFlags)
bool FMouseRiding::RunTest(const FString&)
{
    FRidingInput Input;
    float Yaw = 0;
    Input.Look(Yaw, 90, 200, 100, false, .016f);
    TestTrue(TEXT("W follows mouse"), FRidingInput::Direction(Yaw, 1, 0).Equals(FVector::RightVector));
    TestTrue(TEXT("D follows local right"), FRidingInput::Direction(Yaw, 0, 1).Equals(-FVector::ForwardVector));
    TestTrue(TEXT("Diagonal has no speed bonus"), FMath::IsNearlyEqual(FRidingInput::Direction(Yaw, -1, 1).Size(), 1.));
    TestTrue(TEXT("Zoom and pitch stay bounded"), Input.Pitch == 55 && Input.Zoom == 260);
    Input.Look(Yaw, -45, -200, -100, true, .016f);
    TestTrue(TEXT("Free look leaves heading alone"), Yaw == 90 && Input.Orbit == -45);
    TestTrue(TEXT("Far and low clamps"), Input.Pitch == -75 && Input.Zoom == 1000);
    Input.Look(Yaw, 0, 0, 0, false, .6f);
    TestTrue(TEXT("Release recenters"), Input.Orbit == 0 && Yaw == 90);
    return true;
}
#endif
