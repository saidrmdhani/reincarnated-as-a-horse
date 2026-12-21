#include "Features/RideNaqeeb/AirControlProbe.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "InputKeyEventArgs.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

void UAirControlProbeFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() != NM_Client && FParse::Param(FCommandLine::Get(), TEXT("AirControlCorrections")))
        if (auto* Setting = IConsoleManager::Get().FindConsoleVariable(TEXT("p.NetForceClientAdjustmentPercent")))
            Setting->Set(1.f, ECVF_SetByCode);
}

void UAirControlProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UAirControlProbe, ServerSamples);
    DOREPLIFETIME(UAirControlProbe, ServerNeutralApex);
    DOREPLIFETIME(UAirControlProbe, ServerSteerApex);
    DOREPLIFETIME(UAirControlProbe, ServerNeutralLand);
    DOREPLIFETIME(UAirControlProbe, ServerSteerLand);
}

void UAirControlProbe::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    if (!Horse)
        return;
    auto* Move = Horse->GetCharacterMovement();
    const FVector At = Horse->GetActorLocation();
    if (Horse->HasAuthority())
    {
        if (Move->IsMovingOnGround())
        {
            if (bServerAirborne)
            {
                const float Distance = FVector::Dist2D(ServerStart, At);
                if (++ServerSamples == 1)
                {
                    ServerNeutralApex = ServerApex;
                    ServerNeutralLand = Distance;
                }
                else if (ServerSamples == 2)
                {
                    ServerSteerApex = ServerApex;
                    ServerSteerLand = Distance;
                }
                Horse->ForceNetUpdate();
                bServerAirborne = false;
            }
            ServerStart = At;
            bServerGrounded = true;
        }
        else if (bServerGrounded && Move->IsFalling())
        {
            if (!bServerAirborne)
            {
                bServerAirborne = true;
                ServerTop = At.Z;
                ServerApex = FVector::Dist2D(ServerStart, At);
            }
            else if (At.Z > ServerTop)
            {
                ServerTop = At.Z;
                ServerApex = FVector::Dist2D(ServerStart, At);
            }
        }
    }
    const auto* State = GetWorld()->GetGameState();
    if (GetNetMode() == NM_ListenServer && Horse->IsLocallyControlled() && State && State->PlayerArray.Num() >= 2)
    {
        Drive(*Horse, Delta);
        Elapsed += Delta;
    }
}

void UAirControlProbe::Drive(AHorseRunner& Self, float Delta)
{
    if (Stage == 4)
        return;
    if (Elapsed > 25)
        return Fail(FString::Printf(TEXT("timed out stage %d, server samples %d"), Stage, ServerSamples));
    auto* PC = CastChecked<APlayerController>(Self.GetController());
    auto* Move = Self.GetCharacterMovement();
    const FVector At = Self.GetActorLocation();
    StageTime += Delta;
    const bool bSteering = Stage == 3 && Move->IsFalling() && SteerTime < .30f;
    PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Gamepad_LeftX, IE_Axis, bSteering ? 1.f : 0.f, 1));
    if (bSteering)
        SteerTime += Delta;

    auto Jump = [PC](EInputEvent Event)
    {
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Gamepad_FaceButton_Bottom, Event, Event == IE_Pressed ? 1 : 0));
    };
    if ((Stage == 0 || Stage == 2) && Elapsed > 1 && StageTime > .4f &&
        Move->IsMovingOnGround() && Move->Velocity.Size2D() < 5)
    {
        Start = At;
        LocalTop = At.Z;
        LocalApex = 0;
        SteerTime = 0;
        bSawAir = bReleased = bCaptured = false;
        Jump(IE_Pressed);
        ++Stage;
        StageTime = 0;
    }
    else if (Stage == 1 || Stage == 3)
    {
        if (!bReleased && StageTime > .08f)
        {
            Jump(IE_Released);
            bReleased = true;
        }
        if (Move->IsFalling())
        {
            bSawAir = true;
            if (At.Z > LocalTop)
            {
                LocalTop = At.Z;
                LocalApex = FVector::Dist2D(Start, At);
            }
        }
        else if (bSawAir && !bCaptured && Move->IsMovingOnGround())
        {
            if (Stage == 1)
            {
                NeutralApex = LocalApex;
                NeutralLand = FVector::Dist2D(Start, At);
            }
            else
            {
                SteerApex = LocalApex;
                SteerLand = FVector::Dist2D(Start, At);
            }
            bCaptured = true;
        }
        if (bCaptured && Stage == 1 && ServerSamples >= 1)
        {
            Stage = 2;
            StageTime = 0;
        }
        else if (bCaptured && Stage == 3 && ServerSamples >= 2)
        {
            if (ServerSamples != 2 || NeutralLand > 5 || ServerNeutralLand > 5 ||
                SteerLand < NeutralLand + 15 || ServerSteerLand < ServerNeutralLand + 15 ||
                SteerApex < NeutralApex + 4 || ServerSteerApex < ServerNeutralApex + 4 ||
                SteerLand > 160 || ServerSteerLand > 160 ||
                FMath::Abs(SteerApex - ServerSteerApex) > 12 || FMath::Abs(SteerLand - ServerSteerLand) > 18)
                return Fail(FString::Printf(TEXT("owner neutral %.1f/%.1f steer %.1f/%.1f; server %.1f/%.1f %.1f/%.1f (%d jumps)"),
                    NeutralApex, NeutralLand, SteerApex, SteerLand, ServerNeutralApex, ServerNeutralLand,
                    ServerSteerApex, ServerSteerLand, ServerSamples));
            Stage = 4;
            Pass(FString::Printf(TEXT("owner neutral %.1f/%.1f steer %.1f/%.1f; server %.1f/%.1f %.1f/%.1f"),
                NeutralApex, NeutralLand, SteerApex, SteerLand, ServerNeutralApex, ServerNeutralLand,
                ServerSteerApex, ServerSteerLand));
        }
    }
}
