#include "Features/PaddockFlop/PaddockFlopRapidProbe.h"
#include "Features/PaddockFlop/PaddockFlop.h"
#include "Features/PaddockMouth/PaddockControls.h"
#include "Features/PaddockMouth/PaddockMouth.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Net/UnrealNetwork.h"
#include "UObject/UnrealType.h"
#include "Pasture.h"

void UPaddockFlopRapidProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UPaddockFlopRapidProbe, Samples);
    DOREPLIFETIME(UPaddockFlopRapidProbe, bThirdFlop);
    DOREPLIFETIME(UPaddockFlopRapidProbe, bPeerThirdFlopObserved);
    DOREPLIFETIME(UPaddockFlopRapidProbe, bBoundsRecovered);
    DOREPLIFETIME(UPaddockFlopRapidProbe, bBoundsChecked);
}

void UPaddockFlopRapidProbe::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    const auto* Body = Horse ? Horse->FindComponentByClass<UPaddockFlop>() : nullptr;
    if (Horse && Horse->HasAuthority() && bWaitingForBounds && Body && !Body->IsDown() &&
        Body->Pose.Recovery != ServerBoundsBefore && Horse->GetActorLocation().Z < 3000.)
    {
        bWaitingForBounds = false;
        bBoundsRecovered = true;
        Horse->ForceNetUpdate();
    }
    const auto* State = GetWorld()->GetGameState();
    if (GetNetMode() == NM_ListenServer && Horse && Horse->IsLocallyControlled() && State && State->PlayerArray.Num() >= 2)
    {
        Drive(*Horse, Delta);
        Elapsed += Delta;
    }
}

void UPaddockFlopRapidProbe::ServerSample_Implementation(uint8 Check, uint32 BeforeRescue)
{
    const auto* Body = GetOwner()->FindComponentByClass<UPaddockFlop>();
    const auto* Mouth = GetOwner()->FindComponentByClass<UPaddockMouth>();
    if (!Body || Check > 7 || (Check == 4 && (!Mouth || Mouth->Generation() == BeforeRescue)) ||
        (Check == 6 && Body->Pose.Recovery == BeforeRescue))
        return;
    const bool ExpectedDown = Check == 0 || Check == 2 || Check == 5;
    if (Body->IsDown() == ExpectedDown)
        Samples |= uint8(1u << Check);
    else
        UE_LOG(LogTemp, Warning, TEXT("Flop rapid probe sample %d: down %d expected %d"),
               int(Check), int(Body->IsDown()), int(ExpectedDown));
    GetOwner()->ForceNetUpdate();
}

void UPaddockFlopRapidProbe::ServerMarkThirdFlop_Implementation()
{
    const auto* Body = GetOwner()->FindComponentByClass<UPaddockFlop>();
    if (Body && Body->IsDown() && (Samples & 7) == 7)
    {
        bThirdFlop = true;
        GetOwner()->ForceNetUpdate();
    }
}

void UPaddockFlopRapidProbe::ServerAckPeerThirdFlop_Implementation()
{
    bPeerThirdFlopObserved = true;
    GetOwner()->ForceNetUpdate();
}

void UPaddockFlopRapidProbe::ServerRaiseForFallback_Implementation()
{
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    const auto* Body = Horse->FindComponentByClass<UPaddockFlop>();
    if (!Body || !Body->IsDown())
        return;
    FVector At = Horse->GetActorLocation();
    At.Z = 2600.; // Within bounds, but above the stand footprint's 450 cm floor search.
    Horse->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
}

void UPaddockFlopRapidProbe::ServerTriggerBounds_Implementation()
{
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    const auto* Body = Horse->FindComponentByClass<UPaddockFlop>();
    if (!Body || !Body->IsDown())
        return;
    ServerBoundsBefore = Body->Pose.Recovery;
    bWaitingForBounds = true;
    FVector At = Horse->GetActorLocation();
    At.Z = 4000.;
    Horse->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
}

void UPaddockFlopRapidProbe::ServerCheckBounds_Implementation(uint32 BeforeRecovery)
{
    const auto* Body = GetOwner()->FindComponentByClass<UPaddockFlop>();
    if (bBoundsRecovered && Body && !Body->IsDown() && Body->Pose.Recovery != BeforeRecovery && GetOwner()->GetActorLocation().Z < 3000.)
    {
        bBoundsChecked = true;
        GetOwner()->ForceNetUpdate();
    }
}

void UPaddockFlopRapidProbe::Drive(AHorseRunner& Self, float Delta)
{
    if (Stage == 13)
        return;
    if (Elapsed > 25)
        return Fail(FString::Printf(TEXT("rapid flop stalled in stage %d, samples %d, peer down %d"),
                                    Stage, int(Samples), int(bPeerDown)));
    auto* Body = Self.FindComponentByClass<UPaddockFlop>();
    auto* Mouth = Self.FindComponentByClass<UPaddockMouth>();
    if (!Body || !Mouth)
        return;
    auto* PC = CastChecked<APlayerController>(Self.GetController());
    const FKey Flop = PaddockControls::Current().Get(PaddockControls::EAction::Flop);
    const FKey Rescue = PaddockControls::Current().Get(PaddockControls::EAction::SelfRescue);
    const auto Key = [PC](FKey Button, EInputEvent Event)
    {
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(Button, Event, Event == IE_Pressed ? 1 : 0));
    };
    const auto Advance = [this] { ++Stage; Since = Elapsed; bReleased = bSampled = false; };
    const float Age = Elapsed - Since;
    bool bPeerConfirmedThird = false;
    if (Stage == 3)
        for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
            if (*It != &Self)
                if (const auto* PeerProbe = It->FindComponentByClass<UPaddockFlopRapidProbe>())
                {
                    bPeerConfirmedThird |= PeerProbe->bPeerThirdFlopObserved;
                    if (const auto* Peer = It->FindComponentByClass<UPaddockFlop>(); Peer && Peer->IsDown() && PeerProbe->bThirdFlop)
                    {
                        bPeerDown = true;
                        if (!bPeerAckSent)
                        {
                            ServerAckPeerThirdFlop();
                            bPeerAckSent = true;
                        }
                    }
                }
    if (Stage >= 10)
        for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
            if (*It != &Self)
                if (const auto* PeerProbe = It->FindComponentByClass<UPaddockFlopRapidProbe>(); PeerProbe && PeerProbe->bBoundsRecovered)
                    if (const auto* PeerBody = It->FindComponentByClass<UPaddockFlop>(); PeerBody && !PeerBody->IsDown())
                        bPeerBounds = true;

    switch (Stage)
    {
    case 0:
        if (Elapsed > 1.f)
        {
            if (Body->IsDown())
                return Fail(TEXT("rapid flop must begin standing"));
            Key(Flop, IE_Pressed);
            Advance();
        }
        break;
    case 1:
        if (Age > .035f && !bReleased)
        {
            Key(Flop, IE_Released);
            bReleased = true;
        }
        if (Age > .06f && !bSampled)
        {
            ServerSample(0, 0);
            bSampled = true;
        }
        if (Age > .12f)
        {
            if (!Self.HasAuthority() && FParse::Param(FCommandLine::Get(), TEXT("FlopRequireStale")) && Body->IsDown())
                return Fail(TEXT("first posture arrived before second tap; run with -PktLag=150"));
            Key(Flop, IE_Pressed);
            Advance();
        }
        break;
    case 2:
        if (Age > .04f && !bReleased)
        {
            Key(Flop, IE_Released);
            bReleased = true;
        }
        if (Age > .09f && !bSampled)
        {
            ServerSample(1, 0);
            bSampled = true;
        }
        if (Age > 1.f && (Samples & 3) == 3 && !Body->IsDown())
        {
            Key(Flop, IE_Pressed);
            Advance();
        }
        break;
    case 3:
        if (Age > .06f && !bReleased)
        {
            Key(Flop, IE_Released);
            bReleased = true;
        }
        if (Age > .12f && !bSampled)
        {
            ServerSample(2, 0);
            ServerMarkThirdFlop();
            bSampled = true;
        }
        if (Age > 1.f && (Samples & 7) == 7 && Body->IsDown() && bPeerDown &&
            bPeerThirdFlopObserved && bPeerConfirmedThird)
        {
            Key(Flop, IE_Pressed);
            Advance();
        }
        break;
    case 4:
        if (Age > .06f && !bReleased)
        {
            Key(Flop, IE_Released);
            bReleased = true;
        }
        if (Age > .12f && !bSampled)
        {
            ServerSample(3, 0);
            bSampled = true;
        }
        if (Age > 1.f && Samples == 15 && !Body->IsDown())
        {
            if (!FParse::Param(FCommandLine::Get(), TEXT("FlopRequireStale")))
            {
                Stage = 13;
                return Pass(TEXT("rapid and ordinary flop toggles; server and peer observed posture"));
            }
            if (Self.HasAuthority())
            {
                Key(Flop, IE_Pressed);
                Stage = 10;
                Since = Elapsed;
                bReleased = bSampled = false;
                break;
            }
            RescueRound = Mouth->Generation();
            RescueRevision = Body->Pose.Recovery;
            Key(Rescue, IE_Pressed);
            Advance();
        }
        break;
    case 5:
        if (Age > .035f && !bReleased)
        {
            Key(Rescue, IE_Released);
            bReleased = true;
        }
        if (Age > .12f)
        {
            if (Mouth->Generation() != RescueRound || Body->Pose.Recovery != RescueRevision)
                return Fail(TEXT("rescue arrived before stale flop tap; run with -PktLag=150"));
            // Exercise the opposite split: the new mouth round but stale posture.
            auto* Round = FindFProperty<FUInt32Property>(UPaddockMouth::StaticClass(), TEXT("Round"));
            if (!Round)
                return Fail(TEXT("could not access test-only mouth round"));
            Round->SetPropertyValue_InContainer(Mouth, RescueRound + 1u);
            Key(Flop, IE_Pressed);
            Advance();
        }
        break;
    case 6:
        if (Age > .04f && !bReleased)
        {
            auto* Round = FindFProperty<FUInt32Property>(UPaddockMouth::StaticClass(), TEXT("Round"));
            if (!Round || Mouth->Generation() != RescueRound + 1u || Body->Pose.Recovery != RescueRevision)
                return Fail(TEXT("test-only fresh round and stale posture did not persist through input"));
            Key(Flop, IE_Released);
            Round->SetPropertyValue_InContainer(Mouth, RescueRound);
            bReleased = true;
        }
        if (Age > .09f && !bSampled)
        {
            ServerSample(4, RescueRound);
            bSampled = true;
        }
        if (Age > 1.f && Samples == 31 && Mouth->Generation() != RescueRound &&
            Body->Pose.Recovery != RescueRevision && !Body->IsDown())
        {
            // Simulate posture arriving before Mouth::Round. Restore the owner-only
            // test mutation after the press; the server state is never changed.
            auto* Round = FindFProperty<FUInt32Property>(UPaddockMouth::StaticClass(), TEXT("Round"));
            if (!Round)
                return Fail(TEXT("could not access test-only mouth round"));
            FreshRound = Mouth->Generation();
            Round->SetPropertyValue_InContainer(Mouth, RescueRound);
            Key(Flop, IE_Pressed);
            Advance();
        }
        break;
    case 7:
        if (Age > .06f && !bReleased)
        {
            if (Mouth->Generation() != RescueRound)
                return Fail(TEXT("test-only stale round was not present during fresh flop input"));
            Key(Flop, IE_Released);
            auto* Round = FindFProperty<FUInt32Property>(UPaddockMouth::StaticClass(), TEXT("Round"));
            if (!Round)
                return Fail(TEXT("could not restore test-only mouth round"));
            Round->SetPropertyValue_InContainer(Mouth, FreshRound);
            bReleased = true;
        }
        if (Age > .12f && !bSampled)
        {
            ServerSample(5, 0);
            bSampled = true;
        }
        if (Age > 1.f && Samples == 63 && Body->IsDown())
        {
            FallbackRevision = Body->Pose.Recovery;
            ServerRaiseForFallback();
            Key(Flop, IE_Pressed);
            Advance();
        }
        break;
    case 8:
        if (Age > .035f && !bReleased)
        {
            Key(Flop, IE_Released);
            bReleased = true;
        }
        if (Age > .06f && !bSampled)
        {
            ServerSample(6, FallbackRevision);
            bSampled = true;
        }
        if (Age > .12f)
        {
            if (!Body->IsDown() || Body->Pose.Recovery != FallbackRevision)
                return Fail(TEXT("fallback arrived before stale stand input; run with -PktLag=150"));
            Key(Flop, IE_Pressed);
            Advance();
        }
        break;
    case 9:
        if (Age > .04f && !bReleased)
        {
            Key(Flop, IE_Released);
            bReleased = true;
        }
        if (Age > .09f && !bSampled)
        {
            ServerSample(7, 0);
            bSampled = true;
        }
        if (Age > 1.f && Samples == 255 && !Body->IsDown() && Body->Pose.Recovery != FallbackRevision)
        {
            Key(Flop, IE_Pressed);
            Advance();
        }
        break;
    case 10:
        if (Age > .06f && !bReleased)
        {
            Key(Flop, IE_Released);
            bReleased = true;
        }
        if (Age > 1.f && Body->IsDown())
        {
            BoundsBefore = Body->Pose.Recovery;
            ServerTriggerBounds();
            Advance();
        }
        break;
    case 11:
        if (bBoundsRecovered && !Body->IsDown() && Body->Pose.Recovery != BoundsBefore)
        {
            if (Self.HasAuthority())
            {
                if (bPeerBounds)
                {
                    Stage = 13;
                    Pass(TEXT("rapid toggles and both riders' bounds recovery"));
                }
                break;
            }
            // Recreate the delayed pre-bounds snapshot only on this test owner.
            BoundsAfter = Body->Pose.Recovery;
            Body->Pose.Posture = EPaddockPosture::Limp;
            Body->Pose.Recovery = BoundsBefore;
            Key(Flop, IE_Pressed);
            Advance();
        }
        break;
    case 12:
        if (Age > .06f && !bReleased)
        {
            if (!Body->IsDown() || Body->Pose.Recovery != BoundsBefore)
                return Fail(TEXT("test-only stale bounds posture did not persist through input"));
            Key(Flop, IE_Released);
            Body->Pose.Posture = EPaddockPosture::Standing;
            Body->Pose.Recovery = BoundsAfter;
            bReleased = true;
        }
        if (Age > .12f && !bSampled)
        {
            ServerCheckBounds(BoundsBefore);
            bSampled = true;
        }
        if (Age > 1.f && bBoundsChecked && bPeerBounds && !Body->IsDown())
        {
            Stage = 13;
            Pass(TEXT("rapid toggles, split reset updates, stand fallback and bounds recovery"));
        }
        break;
    }
}
