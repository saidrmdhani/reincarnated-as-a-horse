#include "Features/RideNaqeeb/JumpBufferProbe.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

void UJumpBufferProbe::BeginPlay()
{
    Super::BeginPlay();
    CastChecked<AHorseRunner>(GetOwner())->MovementModeChangedDelegate.AddDynamic(this, &UJumpBufferProbe::MovementChanged);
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
}

void UJumpBufferProbe::MovementChanged(ACharacter* Character, EMovementMode Previous, uint8)
{
    if (Previous == MOVE_Falling || !Character->GetCharacterMovement()->IsFalling() || Character->GetVelocity().Z <= 0 || Character->bClientUpdating)
        return;
    if (Character->HasAuthority())
    {
        ++ServerTakeoffs;
        Character->ForceNetUpdate();
    }
    if (Character->IsLocallyControlled())
        ++LocalTakeoffs;
}

void UJumpBufferProbe::Drive(AHorseRunner& Self, float Dt)
{
    if (Stage == 3)
        return;
    if (Elapsed > 25)
        return Fail(FString::Printf(TEXT("timed out round %d stage %d local %d server %d"), Round, Stage, LocalTakeoffs, ServerTakeoffs));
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
