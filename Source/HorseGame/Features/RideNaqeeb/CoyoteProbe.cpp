#include "Features/RideNaqeeb/CoyoteProbe.h"
#include "Features/SpinJump/SpinJump.h"
#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/RidingMovement.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/GameStateBase.h"
#include "HAL/IConsoleManager.h"
#include "InputKeyEventArgs.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

namespace
{
void Restart(AHorseRunner& Horse)
{
    const FVector At(-400, Horse.GetActorLocation().Y, 1140.15);
    Horse.GetCharacterMovement()->StopMovementImmediately();
    Horse.TeleportTo(At, FRotator::ZeroRotator, false, true);
    Horse.GetCharacterMovement()->SetMovementMode(MOVE_Walking);
    Horse.ForceNetUpdate();
}
}

ACoyotePlatform::ACoyotePlatform()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    auto* Box = CreateDefaultSubobject<UBoxComponent>(TEXT("Platform"));
    SetRootComponent(Box);
    Box->InitBoxExtent(FVector(400, 2000, 50));
    Box->SetCollisionProfileName(TEXT("BlockAll"));
}

void UCoyoteProbeFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() != NM_Client)
    {
        World.SpawnActor<ACoyotePlatform>(ACoyotePlatform::StaticClass(), FVector(-400, 0, 1000), FRotator::ZeroRotator);
        if (FParse::Param(FCommandLine::Get(), TEXT("CoyoteCorrections")))
            if (auto* Setting = IConsoleManager::Get().FindConsoleVariable(TEXT("p.NetForceClientAdjustmentPercent")))
                Setting->Set(1.f, ECVF_SetByCode);
    }
}

void UCoyoteProbeFeature::HorseReady(AHorseRunner& Horse)
{
    Super::HorseReady(Horse);
    if (Horse.HasAuthority())
        Restart(Horse);
}

void UCoyoteProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UCoyoteProbe, bServerRejected);
}

void UCoyoteProbe::BeginPlay()
{
    Super::BeginPlay();
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    CastChecked<URidingMovement>(Horse->GetCharacterMovement())->ReplaySpinMove.AddUObject(this, &UCoyoteProbe::ObservedSpinReplay);
}

void UCoyoteProbe::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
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

void UCoyoteProbe::ObservedSpinReplay(uint8 RequestId)
{
    bSpinReplayed |= RequestId != 0;
}

void UCoyoteProbe::ServerRestart_Implementation()
{
    Restart(*CastChecked<AHorseRunner>(GetOwner()));
}

void UCoyoteProbe::ServerCheckExpired_Implementation()
{
    const auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    const auto* Move = CastChecked<URidingMovement>(Horse->GetCharacterMovement());
    bServerRejected = Move->IsFalling() && !Move->CanUseCoyoteJump() &&
        Horse->GetActorLocation().X > 70 && Horse->GetVelocity().Z < -50;
}

void UCoyoteProbe::Drive(AHorseRunner& Self, float Dt)
{
    auto* Move = CastChecked<URidingMovement>(Self.GetCharacterMovement());
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        if (*It != &Self)
        {
            if (It->GetActorLocation().Z > 1150 && It->GetVelocity().Z > 100)
                bPeerJumped = true;
            if (auto* Spin = It->FindComponentByClass<USpinJump>(); Spin && Spin->HeadAngle() > 20)
                bPeerSpin = true;
        }
    if (Elapsed == 0)
        Self.RequestGait(EHorseGait::Gallop);
    if (Stage == -1)
    {
        if (Self.GetActorLocation().Z > 1100 && Self.GetActorLocation().X < -300 && Move->IsMovingOnGround())
            Stage = 0;
        else
        {
            if (Elapsed > 4.f)
                Fail(TEXT("initial platform position did not replicate"));
            return;
        }
    }
    if (Stage == 0 || Stage == 3)
    {
        Self.AddMovementInput(FVector::ForwardVector);
        if (Move->IsFalling())
        {
            AirTime += Dt;
            const float Delay = Stage == 0 ? .05f : .20f;
            if (AirTime >= Delay)
            {
                CastChecked<APlayerController>(Self.GetController())->InputKey(
                    FInputKeyEventArgs::CreateSimulated(EKeys::SpaceBar, IE_Pressed, 1));
                Stage = Stage == 0 ? 1 : 4;
                AfterJump = 0;
            }
        }
    }
    else if (Stage == 1)
    {
        AfterJump += Dt;
        bLocalJumped |= Self.GetVelocity().Z > 100;
        if (AfterJump > .1f && AfterJump - Dt <= .1f)
            CastChecked<APlayerController>(Self.GetController())->InputKey(
                FInputKeyEventArgs::CreateSimulated(EKeys::SpaceBar, IE_Released, 0));
        if (AfterJump > .18f && AfterJump - Dt <= .18f)
            CastChecked<APlayerController>(Self.GetController())->InputKey(
                FInputKeyEventArgs::CreateSimulated(EKeys::SpaceBar, IE_Pressed, 1));
        if (AfterJump > .24f && AfterJump - Dt <= .24f)
            CastChecked<APlayerController>(Self.GetController())->InputKey(
                FInputKeyEventArgs::CreateSimulated(EKeys::SpaceBar, IE_Released, 0));
        if (auto* Spin = Self.FindComponentByClass<USpinJump>(); Spin && Spin->HeadAngle() > 20)
            bLocalSpin = true;
        if (AfterJump > 1.2f)
        {
            if (!bLocalJumped)
                return Fail(TEXT("late jump did not launch"));
            ServerRestart();
            Stage = 2;
        }
    }
    else if (Stage == 2 && Move->IsMovingOnGround() && Self.GetActorLocation().X < -300)
    {
        AirTime = 0;
        Stage = 3;
    }
    else if (Stage == 4)
    {
        AfterJump += Dt;
        if (AfterJump > .1f && AfterJump - Dt <= .1f)
            CastChecked<APlayerController>(Self.GetController())->InputKey(
                FInputKeyEventArgs::CreateSimulated(EKeys::SpaceBar, IE_Released, 0));
        if (AfterJump > .3f)
        {
            ServerCheckExpired();
            auto* Spin = Self.FindComponentByClass<USpinJump>();
            if (!Spin)
                return Fail(TEXT("spin component missing"));
            Spin->bServerRefused = false;
            Spin->ServerHighJump();
            Stage = 5;
        }
    }
    else if (Stage == 5 && bServerRejected && bPeerJumped && bPeerSpin && bLocalSpin &&
             (!FParse::Param(FCommandLine::Get(), TEXT("CoyoteCorrections")) || Self.HasAuthority() || bSpinReplayed))
    {
        if (Self.Gait != EHorseGait::Gallop)
            return Fail(TEXT("the selected gait changed during correction replay"));
        const auto* Spin = Self.FindComponentByClass<USpinJump>();
        if (Spin && Spin->bServerRefused)
            Pass(TEXT("peer saw a late jump and spin; server rejected expired jump and boost requests"));
    }
    if (Elapsed > 12.f)
        Fail(FString::Printf(TEXT("stage %d, at %s, velocity %s, mode %d, ignored %d, cursor %d, gait %d, max speed %.1f, max accel %.1f, input %s, last input %s, air %.3f, peer jump %d, spins local %d peer %d, replay %d, server rejection %d"),
                             Stage, *Self.GetActorLocation().ToString(), *Self.GetVelocity().ToString(), int(Move->MovementMode),
                             int(Self.GetController()->IsMoveInputIgnored()), int(CastChecked<APlayerController>(Self.GetController())->bShowMouseCursor),
                             int(Self.Gait), Move->GetMaxSpeed(), Move->GetMaxAcceleration(), *Self.GetPendingMovementInputVector().ToString(),
                             *Self.GetLastMovementInputVector().ToString(), AirTime,
                             bPeerJumped, bLocalSpin, bPeerSpin, bSpinReplayed, bServerRejected));
}
