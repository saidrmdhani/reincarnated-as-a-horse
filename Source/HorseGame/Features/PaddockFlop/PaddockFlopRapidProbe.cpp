#include "Features/PaddockFlop/PaddockFlopRapidProbe.h"
#include "Features/PaddockFlop/PaddockFlop.h"
#include "Features/PaddockMouth/PaddockControls.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

void UPaddockFlopRapidProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UPaddockFlopRapidProbe, Samples);
}

void UPaddockFlopRapidProbe::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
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

void UPaddockFlopRapidProbe::ServerSample_Implementation(uint8 Check)
{
    const auto* Body = GetOwner()->FindComponentByClass<UPaddockFlop>();
    if (!Body || Check > 3)
        return;
    const bool ExpectedDown = Check == 0 || Check == 2;
    if (Body->IsDown() == ExpectedDown)
        Samples |= uint8(1u << Check);
    else
        UE_LOG(LogTemp, Warning, TEXT("Flop rapid probe sample %d: down %d expected %d"),
               int(Check), int(Body->IsDown()), int(ExpectedDown));
    GetOwner()->ForceNetUpdate();
}

void UPaddockFlopRapidProbe::Drive(AHorseRunner& Self, float Delta)
{
    if (Stage == 5)
        return;
    if (Elapsed > 25)
        return Fail(FString::Printf(TEXT("rapid flop stalled in stage %d, samples %d, peer down %d"),
                                    Stage, int(Samples), int(bPeerDown)));
    auto* Body = Self.FindComponentByClass<UPaddockFlop>();
    if (!Body)
        return;
    auto* PC = CastChecked<APlayerController>(Self.GetController());
    const FKey Flop = PaddockControls::Current().Get(PaddockControls::EAction::Flop);
    const auto Key = [PC, Flop](EInputEvent Event)
    {
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(Flop, Event, Event == IE_Pressed ? 1 : 0));
    };
    const auto Advance = [this] { ++Stage; Since = Elapsed; bReleased = bSampled = false; };
    const float Age = Elapsed - Since;
    if (Stage == 3)
        for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
            if (*It != &Self)
                if (const auto* Peer = It->FindComponentByClass<UPaddockFlop>(); Peer && Peer->IsDown())
                    bPeerDown = true;

    switch (Stage)
    {
    case 0:
        if (Elapsed > 1.f)
        {
            if (Body->IsDown())
                return Fail(TEXT("rapid flop must begin standing"));
            Key(IE_Pressed);
            Advance();
        }
        break;
    case 1:
        if (Age > .035f && !bReleased)
        {
            Key(IE_Released);
            bReleased = true;
        }
        if (Age > .06f && !bSampled)
        {
            ServerSample(0);
            bSampled = true;
        }
        if (Age > .12f)
        {
            if (!Self.HasAuthority() && FParse::Param(FCommandLine::Get(), TEXT("FlopRequireStale")) && Body->IsDown())
                return Fail(TEXT("first posture arrived before second tap; run with -PktLag=150"));
            Key(IE_Pressed);
            Advance();
        }
        break;
    case 2:
        if (Age > .04f && !bReleased)
        {
            Key(IE_Released);
            bReleased = true;
        }
        if (Age > .09f && !bSampled)
        {
            ServerSample(1);
            bSampled = true;
        }
        if (Age > 1.f && (Samples & 3) == 3 && !Body->IsDown())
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
        if (Age > .12f && !bSampled)
        {
            ServerSample(2);
            bSampled = true;
        }
        if (Age > 1.f && (Samples & 7) == 7 && Body->IsDown() && bPeerDown)
        {
            Key(IE_Pressed);
            Advance();
        }
        break;
    case 4:
        if (Age > .06f && !bReleased)
        {
            Key(IE_Released);
            bReleased = true;
        }
        if (Age > .12f && !bSampled)
        {
            ServerSample(3);
            bSampled = true;
        }
        if (Age > 1.f && Samples == 15 && !Body->IsDown())
        {
            Stage = 5;
            Pass(TEXT("rapid and ordinary flop toggles; server and peer observed posture"));
        }
        break;
    }
}
