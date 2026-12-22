#include "Features/GameFeelFeedback/FeedbackPolicy.h"
#include "Foundation/RidingMovement.h"
#include "Pasture.h"
#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
struct FFeedbackCorrectionWorld
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    AHorseRunner* Horse;
    URidingMovement* Move;
    uint8 Walking;

    FFeedbackCorrectionWorld()
    {
        auto* Ground = NewObject<UBoxComponent>(World->GetWorldSettings());
        Ground->InitBoxExtent({8000, 8000, 50});
        Ground->SetWorldLocation({0, 0, -50});
        Ground->SetCollisionProfileName(TEXT("BlockAll"));
        Ground->RegisterComponent();
        Horse = World->SpawnActor<AHorseRunner>(FVector(0, 0, 90.15), FRotator::ZeroRotator);
        Move = CastChecked<URidingMovement>(Horse->GetCharacterMovement());
        Move->bRunPhysicsWithNoController = true;
        Move->Activate(true);
        Move->SetMovementMode(MOVE_Walking);
        Walking = Move->PackNetworkMovementMode();
        Move->Velocity.Z = -400;
        Move->SetMovementMode(MOVE_Falling);
    }

    ~FFeedbackCorrectionWorld() { World->DestroyWorld(false); }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackCorrection, "HorseGame.GameFeelFeedback.Correction",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FFeedbackCorrection::RunTest(const FString&)
{
    // In both cases the feedback component has seen real falling frames before
    // a server adjustment. Its next observation is after correction + replay.
    for (const bool bReplayJump : {false, true})
    {
        FFeedbackCorrectionWorld Scene;
        GameFeelFeedback::FLanding Landing;
        Landing.ObserveFrame(.1f, -400, true, false, 1.0);
        Landing.ObserveFrame(.1f, -400, true, false, 1.1);
        auto* Data = static_cast<FNetworkPredictionData_Client_Character*>(Scene.Move->GetPredictionData_Client());
        const auto Acknowledged = Data->CreateSavedMove();
        Acknowledged->SetMoveFor(Scene.Horse, .01f, FVector::ZeroVector, *Data);
        Acknowledged->TimeStamp = 1.f;
        if (bReplayJump)
            Scene.Horse->Jump();
        const auto Remaining = Data->CreateSavedMove();
        Remaining->SetMoveFor(Scene.Horse, .01f, FVector::ZeroVector, *Data);
        Remaining->TimeStamp = 2.f;
        Scene.Horse->StopJumping();
        Data->SavedMoves.Add(Acknowledged);
        Data->SavedMoves.Add(Remaining);
        Scene.Move->ClientAdjustPosition_Implementation(1.f, Scene.Horse->GetActorLocation(), FVector::ZeroVector,
            static_cast<FMovementBaseInterfaceData*>(nullptr), NAME_None, false, false, Scene.Walking, TOptional<FRotator>());
        if (!TestTrue(TEXT("A real correction reached walking and queued replay"),
                      Scene.Move->IsMovingOnGround() && Data->bUpdatePosition && Data->SavedMoves.Num() == 1))
            return false;
        if (!TestTrue(TEXT("The remaining saved move actually replayed"), Scene.Move->ClientUpdatePositionAfterServerUpdate()))
            return false;
        if (bReplayJump)
        {
            if (!TestTrue(TEXT("Replay can return the corrected rider to falling"), Scene.Move->IsFalling()))
                return false;
            TestEqual(TEXT("A transient replay landing does not buzz"),
                      Landing.ObserveFrame(.016f, Scene.Move->Velocity.Z, true, false, 1.2), 0.f);
            Scene.Move->SetMovementMode(MOVE_Walking);
            TestTrue(TEXT("The later grounded frame keeps the original fall's feedback"),
                     Landing.ObserveFrame(.016f, 0, false, true, 1.3) > 0.f);
        }
        else
        {
            if (!TestTrue(TEXT("The corrected rider remains grounded after replay"), Scene.Move->IsMovingOnGround()))
                return false;
            TestTrue(TEXT("The final grounded frame produces landing feedback"),
                     Landing.ObserveFrame(.016f, 0, false, true, 1.2) > 0.f);
            TestEqual(TEXT("Later grounded frames do not repeat feedback"),
                      Landing.ObserveFrame(.016f, 0, false, true, 1.3), 0.f);
        }
    }
    return true;
}
#endif
