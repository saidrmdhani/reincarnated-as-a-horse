#include "Features/PaddockFlop/PaddockFlopRecoveryOrderProbe.h"
#include "Features/PaddockFlop/PaddockFlop.h"
#include "Features/PaddockMouth/PaddockControls.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

void UPaddockFlopRecoveryOrderProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UPaddockFlopRecoveryOrderProbe, Target);
    DOREPLIFETIME(UPaddockFlopRecoveryOrderProbe, bServerMoved);
}

void UPaddockFlopRecoveryOrderProbe::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    const auto* State = GetWorld()->GetGameState();
    if (GetNetMode() == NM_ListenServer && Horse && Horse->IsLocallyControlled() && State && State->PlayerArray.Num() >= 2)
    {
        Drive(*Horse, Delta);
        Elapsed += Delta;
    }
}

bool UPaddockFlopRecoveryOrderProbe::CaptureRecovery(const FVector& At, float Yaw, uint8 Flops)
{
    if (!bArmed || bCaptured)
        return false;
    CapturedAt = At;
    CapturedYaw = Yaw;
    CapturedFlops = Flops;
    bCaptured = true;
    bArmed = false;
    return true;
}

void UPaddockFlopRecoveryOrderProbe::ServerMoveDownRider_Implementation()
{
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    const auto* Body = Horse->FindComponentByClass<UPaddockFlop>();
    if (!Body || !Body->IsDown())
        return;
    const FVector Destination = Horse->GetActorLocation() + FVector(1200., 0, 0);
    if (!Horse->SetActorLocation(Destination, false, nullptr, ETeleportType::TeleportPhysics))
        return;
    Target = Destination;
    bServerMoved = true;
    Horse->ForceNetUpdate();
}

void UPaddockFlopRecoveryOrderProbe::Drive(AHorseRunner& Self, float Delta)
{
    if (Stage == 4)
        return;
    if (Self.HasAuthority())
    {
        Stage = 4;
        return Pass(TEXT("listen host waits for the remote owner's recovery-order check"));
    }
    if (Elapsed > 25)
        return Fail(FString::Printf(TEXT("recovery-order probe stalled in stage %d, captured %d, moved %d"),
                                    Stage, int(bCaptured), int(bServerMoved)));
    auto* Body = Self.FindComponentByClass<UPaddockFlop>();
    if (!Body)
        return;
    auto* PC = CastChecked<APlayerController>(Self.GetController());
    const FKey Flop = PaddockControls::Current().Get(PaddockControls::EAction::Flop);
    const auto Key = [PC, Flop](EInputEvent Event)
    {
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(Flop, Event, Event == IE_Pressed ? 1 : 0));
    };
    const auto Advance = [this] { ++Stage; Since = Elapsed; bReleased = false; };
    const float Age = Elapsed - Since;
    switch (Stage)
    {
    case 0:
        if (Elapsed > 1.f)
        {
            if (Body->IsDown())
                return Fail(TEXT("recovery-order probe must start standing"));
            Key(IE_Pressed);
            Advance();
        }
        break;
    case 1:
        if (Age > .06f && !bReleased)
        {
            Key(IE_Released);
            bReleased = true;
        }
        if (Age > 1.f && Body->IsDown())
        {
            bArmed = true;
            Key(IE_Pressed);
            Advance();
        }
        break;
    case 2:
        if (Age > .06f && !bReleased)
        {
            Key(IE_Released);
            bReleased = true;
        }
        if (Age > .2f && bCaptured && !Body->IsDown())
        {
            Key(IE_Pressed);
            Advance();
        }
        break;
    case 3:
        if (Age > .06f && !bReleased)
        {
            Key(IE_Released);
            bReleased = true;
        }
        if (Age > .12f && !bMoveSent)
        {
            ServerMoveDownRider();
            bMoveSent = true;
        }
        if (bServerMoved && Body->IsDown() &&
            FVector::DistSquared2D(Target, CapturedAt) > FMath::Square(700.) &&
            FVector::DistSquared2D(Body->DownAt, Target) < FMath::Square(100.) &&
            FVector::DistSquared2D(Self.GetActorLocation(), Target) < FMath::Square(100.))
        {
            // Release the actual response after observing the newer authoritative pose.
            // Check immediately, before a later movement tick could hide a rewind.
            Body->ClientRecovered_Implementation(CapturedAt, CapturedYaw, CapturedFlops);
            if (FVector::DistSquared2D(Self.GetActorLocation(), Target) > FMath::Square(100.))
                return Fail(TEXT("delayed stand response rewound the newly down owner"));
            Stage = 4;
            Pass(TEXT("delayed stand response did not rewind the newly down owner"));
        }
        break;
    }
}
