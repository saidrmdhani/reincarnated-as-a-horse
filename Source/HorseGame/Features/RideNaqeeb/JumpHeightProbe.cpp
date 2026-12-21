#include "Features/RideNaqeeb/JumpHeightProbe.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "UnrealClient.h"

void UJumpHeightProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UJumpHeightProbe, ServerTap);
    DOREPLIFETIME(UJumpHeightProbe, ServerHold);
}

void UJumpHeightProbe::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    if (!Horse)
        return;
    auto* Move = Horse->GetCharacterMovement();
    if (Horse->HasAuthority())
    {
        if (Move->IsMovingOnGround())
        {
            if (bServerAirborne)
            {
                const float Rise = ServerTop - ServerGround;
                if (++ServerJumps == 1) ServerTap = Rise;
                else if (ServerJumps == 2) ServerHold = Rise;
                Horse->ForceNetUpdate();
                bServerAirborne = false;
            }
            ServerGround = Horse->GetActorLocation().Z;
            bServerGrounded = true;
        }
        else if (bServerGrounded && Move->IsFalling())
        {
            if (!bServerAirborne)
                ServerTop = Horse->GetActorLocation().Z;
            bServerAirborne = true;
            ServerTop = FMath::Max(ServerTop, float(Horse->GetActorLocation().Z));
        }
    }
    const auto* State = GetWorld()->GetGameState();
    if (GetNetMode() == NM_ListenServer && Horse->IsLocallyControlled() && State && State->PlayerArray.Num() >= 2)
    {
        Drive(*Horse, Delta);
        Elapsed += Delta;
    }
}

void UJumpHeightProbe::Drive(AHorseRunner& Self, float Delta)
{
    if (Stage == 4)
    {
        // Capture after the measured jumps: screenshot readback can hitch.
        if (FParse::Param(FCommandLine::Get(), TEXT("JumpHeightView")) && FApp::CanEverRender())
        {
            auto* PC = CastChecked<APlayerController>(Self.GetController());
            const float Before = StageTime;
            StageTime += Delta;
            if (Before < .5f && StageTime >= .5f)
                PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::SpaceBar, IE_Pressed, 1));
            if (Before < .95f && StageTime >= .95f)
            {
                const FString Dir = FPaths::ProjectDir() / TEXT("ValidationCaptures/Local/JumpHeight");
                IFileManager::Get().MakeDirectory(*Dir, true);
                FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(Dir / TEXT("HeldApex.png")), true, true);
            }
            if (Before < 1.1f && StageTime >= 1.1f)
                PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::SpaceBar, IE_Released, 0));
        }
        return;
    }
    if (Elapsed > 20)
        return Fail(FString::Printf(TEXT("jump height timed out at stage %d (server %.1f, %.1f)"), Stage, ServerTap, ServerHold));
    auto* Move = Self.GetCharacterMovement();
    auto* PC = CastChecked<APlayerController>(Self.GetController());
    auto Key = [PC](EInputEvent Event)
    {
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::SpaceBar, Event, Event == IE_Pressed ? 1 : 0));
    };
    StageTime += Delta;
    if ((Stage == 0 || Stage == 2) && Elapsed > 1 && StageTime > .4f && Move->IsMovingOnGround())
    {
        Ground = Top = Self.GetActorLocation().Z;
        Key(IE_Pressed);
        ++Stage;
        StageTime = 0;
        bReleased = false;
    }
    else if (Stage == 1 || Stage == 3)
    {
        Top = FMath::Max(Top, float(Self.GetActorLocation().Z));
        if (!bReleased && StageTime > (Stage == 1 ? .06f : .55f))
        {
            Key(IE_Released);
            bReleased = true;
        }
        if (bReleased && StageTime > .7f && Move->IsMovingOnGround())
        {
            const float Rise = Top - Ground;
            if (Stage == 1)
            {
                Tap = Rise;
                Stage = 2;
                StageTime = 0;
            }
            else if (ServerTap > 0 && ServerHold > 0)
            {
                if (Tap < 80 || Tap > 100 || Rise < Tap + 12 || Rise > Tap + 40 ||
                    FMath::Abs(ServerTap - Tap) > 8 || FMath::Abs(ServerHold - Rise) > 8)
                    return Fail(FString::Printf(TEXT("local tap %.1f hold %.1f; server %.1f %.1f"), Tap, Rise, ServerTap, ServerHold));
                Stage = 4;
                StageTime = 0;
                Pass(FString::Printf(TEXT("tap %.1f hold %.1f; server %.1f %.1f"), Tap, Rise, ServerTap, ServerHold));
            }
        }
    }
}
