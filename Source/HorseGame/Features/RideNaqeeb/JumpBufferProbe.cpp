#include "Features/RideNaqeeb/JumpBufferProbe.h"
#include "Foundation/RidingMovement.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

void UJumpBufferProbe::BeginPlay()
{
    Super::BeginPlay();
    bDiagnostics = FParse::Param(FCommandLine::Get(), TEXT("JumpBufferDiagnostics"));
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    Horse->MovementModeChangedDelegate.AddDynamic(this, &UJumpBufferProbe::MovementChanged);
    Horse->JumpInputPressed.AddUObject(this, &UJumpBufferProbe::InputEdge);
    Horse->JumpInputConsumed.AddUObject(this, &UJumpBufferProbe::InputConsumed);
    if (Horse->HasAuthority() && bDiagnostics)
        CastChecked<URidingMovement>(Horse->GetCharacterMovement())->ServerMoveObserved.AddUObject(this, &UJumpBufferProbe::AuthorityMove);
}

void UJumpBufferProbe::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(DeltaTime, TickType, Tick);
    if (GetNetMode() != NM_ListenServer)
        return;
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    const auto* State = GetWorld()->GetGameState();
    if (!Horse || !State || State->PlayerArray.Num() < 2)
        return;
    if (Horse->IsLocallyControlled())
        Drive(*Horse, DeltaTime);
    else
        Watch(*Horse, DeltaTime);
    Elapsed += DeltaTime;
}

void UJumpBufferProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UJumpBufferProbe, ServerTakeoffs);
    DOREPLIFETIME(UJumpBufferProbe, ServerLandings);
    DOREPLIFETIME(UJumpBufferProbe, ServerDecodedMoves);
    DOREPLIFETIME(UJumpBufferProbe, ServerJumpMoves);
    DOREPLIFETIME(UJumpBufferProbe, ServerLastMoveTime);
    DOREPLIFETIME(UJumpBufferProbe, ServerLastJumpTime);
}

void UJumpBufferProbe::InputEdge()
{
    ++LocalEdges;
    if (bDiagnostics)
        UE_LOG(LogTemp, Display, TEXT("JumpBuffer sampled edge %d horse %s %s at %.6f"), LocalEdges,
               *GetOwner()->GetName(), *DiagnosticState(*CastChecked<AHorseRunner>(GetOwner())), GetWorld()->GetTimeSeconds());
}

void UJumpBufferProbe::InputConsumed(bool bBuffered, bool bCoyote)
{
    ++LocalConsumptions;
    if (!bDiagnostics)
        return;
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    const auto* Move = Horse->GetCharacterMovement();
    const auto* Data = !Horse->HasAuthority() && Move->HasPredictionData_Client()
        ? Move->GetPredictionData_Client_Character() : nullptr;
    UE_LOG(LogTemp, Display, TEXT("JumpBuffer consumed %d horse %s buffered %d coyote %d owner timestamp %.6f %s at %.6f"),
           LocalConsumptions, *Horse->GetName(), int(bBuffered), int(bCoyote), Data ? Data->CurrentTimeStamp : -1.f,
           *DiagnosticState(*Horse), GetWorld()->GetTimeSeconds());
}

void UJumpBufferProbe::AuthorityMove(float TimeStamp, uint8 Flags)
{
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    const auto* Move = CastChecked<URidingMovement>(Horse->GetCharacterMovement());
    ++ServerDecodedMoves;
    ServerLastMoveTime = TimeStamp;
    const bool Jump = !!(Flags & FSavedMove_Character::FLAG_JumpPressed);
    if (Jump)
    {
        ++ServerJumpMoves;
        ServerLastJumpTime = TimeStamp;
    }
    UE_LOG(LogTemp, Display, TEXT("JumpBuffer decoded horse %s timestamp %.6f flags 0x%02x jump %d mode %d Z %.2f Vz %.2f pressed %d wasJumping %d count %d coyote %.3f server jumps %d/%d"),
           *Horse->GetName(), TimeStamp, uint32(Flags), int(Jump), int(Move->MovementMode), Horse->GetActorLocation().Z,
           Move->Velocity.Z, int(Horse->bPressedJump), int(Horse->bWasJumping), Horse->JumpCurrentCount,
           Move->CoyoteTimeLeft, ServerTakeoffs, ServerLandings);
}

FString UJumpBufferProbe::DiagnosticState(AHorseRunner& Self) const
{
    const auto* Move = Self.GetCharacterMovement();
    return FString::Printf(TEXT("round %d stage %d age %.3f released %d suppressed %d mode %d Z %.2f Vz %.2f "
                                "owner edges %d consumed %d takeoffs %d landings %d replay transitions %d "
                                "server takeoffs %d landings %d decoded %d jump moves %d last %.6f last jump %.6f diagnostics %d"),
        Round, Stage, StageTime, int(bReleased), int(bSuppressed), int(Move->MovementMode), Self.GetActorLocation().Z,
        Move->Velocity.Z, LocalEdges, LocalConsumptions, LocalTakeoffs, LocalLandings, LocalReplayTransitions,
        ServerTakeoffs, ServerLandings, ServerDecodedMoves, ServerJumpMoves, ServerLastMoveTime, ServerLastJumpTime, int(bDiagnostics));
}

void UJumpBufferProbe::MovementChanged(ACharacter* Character, EMovementMode Previous, uint8)
{
    auto* Move = Character->GetCharacterMovement();
    if (Character->bClientUpdating)
    {
        if (Character->IsLocallyControlled())
            ++LocalReplayTransitions;
        if (bDiagnostics)
            UE_LOG(LogTemp, Display, TEXT("JumpBuffer replay transition horse %s old %d new %d"),
                   *Character->GetName(), int(Previous), int(Move->MovementMode));
        return;
    }
    const bool Takeoff = Previous != MOVE_Falling && Move->IsFalling() && Character->GetVelocity().Z > 0;
    const bool Landed = Previous == MOVE_Falling && Move->IsMovingOnGround();
    if (Landed)
    {
        if (Character->HasAuthority() && bServerFlight)
        {
            ++ServerLandings;
            bServerFlight = false;
            Character->ForceNetUpdate();
        }
        if (Character->IsLocallyControlled() && bLocalFlight)
        {
            ++LocalLandings;
            bLocalFlight = false;
        }
    }
    if (!Takeoff && !Landed)
        return;
    if (bDiagnostics)
        UE_LOG(LogTemp, Display, TEXT("JumpBuffer %s horse %s authority %d local %d old %d new %d Z %.2f Vz %.2f local %d/%d server %d/%d"),
               Takeoff ? TEXT("takeoff") : TEXT("landing"), *Character->GetName(), int(Character->HasAuthority()),
               int(Character->IsLocallyControlled()), int(Previous), int(Move->MovementMode), Character->GetActorLocation().Z,
               Move->Velocity.Z, LocalTakeoffs, LocalLandings, ServerTakeoffs, ServerLandings);
    if (!Takeoff)
        return;
    if (Character->HasAuthority())
    {
        ++ServerTakeoffs;
        bServerFlight = true;
        Character->ForceNetUpdate();
    }
    if (Character->IsLocallyControlled())
    {
        ++LocalTakeoffs;
        bLocalFlight = true;
    }
}

void UJumpBufferProbe::Drive(AHorseRunner& Self, float Dt)
{
    if (Stage == 3)
        return;
    if (Elapsed > 25)
        return Fail(TEXT("timed out: ") + DiagnosticState(Self));
    auto* PC = CastChecked<APlayerController>(Self.GetController());
    auto* Move = Self.GetCharacterMovement();
    auto Key = [PC](EInputEvent Event) {
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::SpaceBar, Event, Event == IE_Pressed ? 1 : 0));
    };
    StageTime += Dt;
    if (Stage == 0 && Elapsed > 1 && Move->IsMovingOnGround())
    {
        GroundZ = Self.GetActorLocation().Z;
        Key(IE_Pressed);
        Stage = 1;
        StageTime = 0;
        bReleased = bSuppressed = false;
    }
    else if (Stage == 1)
    {
        if (!bReleased && StageTime > .08f)
        {
            Key(IE_Released);
            bReleased = true;
        }
        if (bReleased && Move->IsFalling() && Move->Velocity.Z < -100 && Self.GetActorLocation().Z < GroundZ + 45)
        {
            Key(IE_Pressed);
            Stage = 2;
            StageTime = 0;
            bReleased = false;
        }
    }
    else if (Stage == 2)
    {
        if (!bReleased && StageTime > .035f)
        {
            Key(IE_Released);
            bReleased = true;
            if (Round == 1)
                PC->bShowMouseCursor = bSuppressed = true;
            else if (Round == 2)
            {
                PC->SetIgnoreMoveInput(true);
                bSuppressed = true;
            }
        }
        const int32 Expected = Round == 0 ? 2 : Round + 2;
        if (LocalTakeoffs > Expected || ServerTakeoffs > Expected)
            return Fail(TEXT("a suppressed buffered jump fired"));
        if (StageTime > .3f && Move->IsMovingOnGround() && LocalTakeoffs == Expected && ServerTakeoffs == Expected)
        {
            if (bSuppressed && Round == 1)
                PC->bShowMouseCursor = false;
            else if (bSuppressed && Round == 2)
                PC->SetIgnoreMoveInput(false);
            if (++Round == 3)
            {
                Stage = 3;
                Pass(TEXT("buffered landing jumped on client and server; menu and ignored input cancelled later buffered jumps"));
            }
            else
            {
                Stage = 0;
                StageTime = 0;
            }
        }
    }
}
