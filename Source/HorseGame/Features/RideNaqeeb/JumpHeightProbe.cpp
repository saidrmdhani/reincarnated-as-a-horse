#include "Features/RideNaqeeb/JumpHeightProbe.h"
#include "Foundation/RidingMovement.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "UnrealClient.h"

namespace
{
bool HeightDiagnostics()
{
    return FParse::Param(FCommandLine::Get(), TEXT("JumpHeightDiagnostics"));
}
}

void UJumpHeightProbe::BeginPlay()
{
    Super::BeginPlay();
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    Horse->MovementModeChangedDelegate.AddDynamic(this, &UJumpHeightProbe::MovementChanged);
    Horse->JumpInputPressed.AddUObject(this, &UJumpHeightProbe::InputEdge);
    Horse->JumpInputConsumed.AddUObject(this, &UJumpHeightProbe::InputConsumed);
    if (Horse->HasAuthority() && HeightDiagnostics())
        CastChecked<URidingMovement>(Horse->GetCharacterMovement())->ServerMoveObserved.AddUObject(this, &UJumpHeightProbe::AuthorityMove);
}

void UJumpHeightProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UJumpHeightProbe, ServerTap);
    DOREPLIFETIME(UJumpHeightProbe, ServerHold);
    DOREPLIFETIME(UJumpHeightProbe, ServerJumps);
    DOREPLIFETIME(UJumpHeightProbe, ServerTakeoffs);
    DOREPLIFETIME(UJumpHeightProbe, ServerLandings);
}

void UJumpHeightProbe::InputEdge()
{
    ++LocalEdges;
    if (HeightDiagnostics())
        UE_LOG(LogTemp, Display, TEXT("JumpHeight edge %d stage %d horse %s at %.3f"),
               LocalEdges, Stage, *GetNameSafe(GetOwner()), GetWorld()->GetTimeSeconds());
}

void UJumpHeightProbe::InputConsumed(bool bBuffered, bool bCoyote)
{
    ++LocalConsumptions;
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    if (HeightDiagnostics())
    {
        const auto* Move = Horse->GetCharacterMovement();
        const auto* Data = !Horse->HasAuthority() && Move->HasPredictionData_Client()
            ? Move->GetPredictionData_Client_Character() : nullptr;
        UE_LOG(LogTemp, Display, TEXT("JumpHeight consumed %d stage %d horse %s buffered %d coyote %d mode %d Z %.2f Vz %.2f client timestamp %.6f"),
               LocalConsumptions, Stage, *Horse->GetName(), int(bBuffered), int(bCoyote), int(Move->MovementMode),
               Horse->GetActorLocation().Z, Move->Velocity.Z, Data ? Data->CurrentTimeStamp : -1.f);
    }
}

void UJumpHeightProbe::MovementChanged(ACharacter* Character, EMovementMode Previous, uint8)
{
    auto* Move = Character->GetCharacterMovement();
    if (Character->bClientUpdating)
    {
        if (Character->IsLocallyControlled())
            ++LocalReplayTransitions;
        if (HeightDiagnostics())
            UE_LOG(LogTemp, Display, TEXT("JumpHeight replay mode transition horse %s old %d new %d"),
                   *Character->GetName(), int(Previous), int(Move->MovementMode));
        return;
    }
    const bool Takeoff = Previous != MOVE_Falling && Move->IsFalling() && Move->Velocity.Z > 0;
    const bool Landed = Previous == MOVE_Falling && Move->IsMovingOnGround();
    if (!Takeoff && !Landed)
        return;
    if (Character->HasAuthority())
    {
        if (Takeoff)
        {
            ++ServerTakeoffs;
            bServerFlight = true;
        }
        else if (bServerFlight)
        {
            ++ServerLandings;
            bServerFlight = false;
        }
        Character->ForceNetUpdate();
    }
    if (Character->IsLocallyControlled())
    {
        if (Takeoff)
        {
            ++LocalTakeoffs;
            bLocalFlight = true;
        }
        else if (bLocalFlight)
        {
            ++LocalLandings;
            bLocalFlight = false;
        }
    }
    if (HeightDiagnostics())
        UE_LOG(LogTemp, Display, TEXT("JumpHeight %s horse %s authority %d local %d stage %d server %d/%d owner %d/%d Z %.2f Vz %.2f"),
               Takeoff ? TEXT("takeoff") : TEXT("landing"), *Character->GetName(), int(Character->HasAuthority()),
               int(Character->IsLocallyControlled()), Stage, ServerTakeoffs, ServerLandings, LocalTakeoffs, LocalLandings,
               Character->GetActorLocation().Z, Move->Velocity.Z);
}

void UJumpHeightProbe::AuthorityMove(float TimeStamp, uint8 Flags)
{
    const auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    const auto* Move = CastChecked<URidingMovement>(Horse->GetCharacterMovement());
    // The opt-in movement hook runs after decoding and before CheckJumpInput.
    UE_LOG(LogTemp, Display, TEXT("JumpHeight decoded horse %s timestamp %.6f flags 0x%02x jump %d mode %d Z %.2f Vz %.2f pressed %d wasJumping %d count %d coyote %.3f"),
           *Horse->GetName(), TimeStamp, uint32(Flags), int(!!(Flags & FSavedMove_Character::FLAG_JumpPressed)),
           int(Move->MovementMode), Horse->GetActorLocation().Z, Move->Velocity.Z, int(Horse->bPressedJump),
           int(Horse->bWasJumping), Horse->JumpCurrentCount, Move->CoyoteTimeLeft);
}

FString UJumpHeightProbe::DiagnosticState(AHorseRunner& Self) const
{
    const auto* Move = Self.GetCharacterMovement();
    return FString::Printf(TEXT("stage %d age %.2f released %d mode %d Z %.2f Vz %.2f rise %.2f tap %.2f "
                                "owner edges %d consumed %d takeoffs %d landings %d replay transitions %d "
                                "server samples %d takeoffs %d landings %d tap %.2f hold %.2f"),
        Stage, StageTime, int(bReleased), int(Move->MovementMode), Self.GetActorLocation().Z, Move->Velocity.Z,
        Top - Ground, Tap, LocalEdges, LocalConsumptions, LocalTakeoffs, LocalLandings, LocalReplayTransitions,
        ServerJumps, ServerTakeoffs, ServerLandings, ServerTap, ServerHold);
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
                if (HeightDiagnostics())
                    UE_LOG(LogTemp, Display, TEXT("JumpHeight server sample %d horse %s rise %.2f takeoffs %d landings %d"),
                           ServerJumps, *Horse->GetName(), Rise, ServerTakeoffs, ServerLandings);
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
        return Fail(TEXT("jump height timed out: ") + DiagnosticState(Self));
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
        if (HeightDiagnostics())
            UE_LOG(LogTemp, Display, TEXT("JumpHeight press horse %s %s"), *Self.GetName(), *DiagnosticState(Self));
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
            if (HeightDiagnostics())
                UE_LOG(LogTemp, Display, TEXT("JumpHeight release horse %s %s"), *Self.GetName(), *DiagnosticState(Self));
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
