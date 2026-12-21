#include "Features/PaddockFlop/PaddockFlopProbe.h"
#include "Features/PaddockFlop/PaddockFlop.h"
#include "Features/PaddockMouth/PaddockMouth.h"
#include "Features/PaddockMouth/PaddockControls.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Pasture.h"
#include "Net/UnrealNetwork.h"

void UPaddockFlopProbe::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick)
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

void UPaddockFlopProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UPaddockFlopProbe, bSawOffers);
}

void UPaddockFlopProbe::ServerSawOffers_Implementation()
{
    bSawOffers = true;
    GetOwner()->ForceNetUpdate();
}

void UPaddockFlopProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    if (Phase == 8)
        return;
    if (Elapsed > 28)
        return Fail(FString::Printf(TEXT("recovery stalled at phase %d"), Phase));
    auto* Body = Self.FindComponentByClass<UPaddockFlop>();
    auto* Mouth = Self.FindComponentByClass<UPaddockMouth>();
    UPaddockFlop* Friend = nullptr;
    UPaddockFlopProbe* FriendProbe = nullptr;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        if (*It != &Self)
        {
            Friend = It->FindComponentByClass<UPaddockFlop>();
            FriendProbe = It->FindComponentByClass<UPaddockFlopProbe>();
        }
    if (!Body || !Mouth || !Friend || !FriendProbe)
        return;
    const auto Advance = [this] { ++Phase; Since = Elapsed; bKeyReleased = false; };
    const float Age = Elapsed - Since;
    const bool Gamepad = FParse::Param(FCommandLine::Get(), TEXT("PaddockGamepad"));
    const bool Remapped = FParse::Param(FCommandLine::Get(), TEXT("PaddockRemap"));
    const bool EventInput = Gamepad || Remapped;
    using PaddockControls::EAction;
    const auto& Keys = PaddockControls::Current();
    if (Remapped && (Keys.Get(EAction::Flop) != EKeys::Zero || Keys.Get(EAction::Release) != EKeys::Z ||
                     Keys.Get(EAction::Tail) != EKeys::F2 || Keys.Get(EAction::Brace) != EKeys::F3 ||
                     Keys.Get(EAction::SelfRescue) != EKeys::F4))
        return Fail(TEXT("remapped recovery keys did not load"));
    const FKey ReleaseKey = Gamepad ? EKeys::Gamepad_FaceButton_Right : Keys.Get(EAction::Release);
    const FKey FlopKey = Gamepad ? EKeys::Gamepad_RightShoulder : Keys.Get(EAction::Flop);
    const FKey TailKey = Gamepad ? EKeys::Gamepad_DPad_Left : Keys.Get(EAction::Tail);
    const FKey BraceKey = Gamepad ? EKeys::Gamepad_DPad_Right : Keys.Get(EAction::Brace);
    const FKey RescueKey = Gamepad ? EKeys::Gamepad_DPad_Right : Keys.Get(EAction::SelfRescue);
    auto* PC = CastChecked<APlayerController>(Self.GetController());
    const auto Key = [PC](FKey K, EInputEvent E)
    {
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(K, E, E == IE_Pressed ? 1 : 0));
    };
    const auto Release = [&](FKey K)
    {
        if (EventInput && !bKeyReleased && Age > .2f)
        {
            Key(K, IE_Released);
            bKeyReleased = true;
        }
    };
    switch (Phase)
    {
    case 0:
        if (Remapped && Age > .05f && !bOldPressed)
        {
            Key(EKeys::F, IE_Pressed); // Old flop key must no longer act.
            bOldPressed = true;
        }
        if (Remapped && Age > .15f && !bOldReleased)
        {
            Key(EKeys::F, IE_Released);
            bOldReleased = true;
        }
        if (Gamepad && !bGaitSet)
        {
            Self.RequestGait(EHorseGait::Canter);
            bGaitSet = true;
        }
        if (EventInput && Age > .2f && !bPriorityPressed)
        {
            Key(ReleaseKey, IE_Pressed);
            Key(FlopKey, IE_Pressed);
            bPriorityPressed = true;
        }
        if (EventInput && Age > .4f && !bPriorityReleased)
        {
            Key(ReleaseKey, IE_Released);
            Key(FlopKey, IE_Released);
            bPriorityReleased = true;
        }
        if (Gamepad && Age > .55f && !bModifierHeld)
        {
            GaitBeforeVote = uint8(Self.Gait);
            Key(EKeys::Gamepad_Special_Left, IE_Pressed);
            bModifierHeld = true;
        }
        if (Gamepad && Age > .7f && !bVotePressed)
        {
            Key(EKeys::Gamepad_DPad_Down, IE_Pressed);
            bVotePressed = true;
        }
        if (Gamepad && Age > .85f && !bVoteReleased)
        {
            Key(EKeys::Gamepad_DPad_Down, IE_Released);
            Key(EKeys::Gamepad_Special_Left, IE_Released);
            bVoteReleased = true;
        }
        if (Age > (EventInput ? 1.05f : .75f))
        {
            if (EventInput && Body->IsDown())
                return Fail(TEXT("simultaneous release and flop did not prioritize release"));
            if (Gamepad && (GaitBeforeVote != uint8(EHorseGait::Canter) || uint8(Self.Gait) != GaitBeforeVote))
                return Fail(TEXT("modified veto changed gait"));
            if (EventInput) Key(TailKey, IE_Pressed);
            else Body->RequestOffer();
            Advance();
        }
        break;
    case 1:
        Release(TailKey);
        if (!bOfferAckSent && Body->IsOffered() && Friend->IsOffered())
        {
            bOfferAckSent = true;
            ServerSawOffers();
        }
        if (Age > .7f && bSawOffers && FriendProbe->bSawOffers)
            Advance();
        break;
    case 2:
        if (Age > .6f)
        {
            if (EventInput)
            {
                Key(ReleaseKey, IE_Pressed);
                Key(BraceKey, IE_Pressed);
            }
            else
            {
                Mouth->LetGo();
                Body->RequestLaunch(); // The immediate re-grab window must reject this.
            }
            Advance();
        }
        break;
    case 3:
        if (EventInput && !bKeyReleased && Age > .2f)
        {
            Key(ReleaseKey, IE_Released);
            Key(BraceKey, IE_Released);
            bKeyReleased = true;
        }
        if (Body->IsLaunchReady() || !Body->IsDown())
            return Fail(TEXT("release did not leave the rider safely limp"));
        if (Age > 1.4f && !Body->IsOffered() && !Body->Holder())
        {
            if (EventInput) Key(BraceKey, IE_Pressed);
            else Body->RequestLaunch();
            Advance();
        }
        break;
    case 4:
        Release(BraceKey);
        if (Age > .8f && Body->IsLaunchReady())
        {
            if (EventInput) Key(FlopKey, IE_Pressed);
            else Body->RequestFlop();
            Advance();
            Start = Self.GetActorLocation();
        }
        break;
    case 5:
        Release(FlopKey);
        if (Body->IsDown())
            return;
        Self.AddMovementInput(FVector::ForwardVector);
        // Standing revokes the previous pose and protects the rider for 0.8 s.
        if ((!EventInput || Age > 1.1f) && !Friend->IsDown() && Self.GetActorLocation().X > Start.X + 55)
        {
            if (EventInput)
            {
                RescueRound = Mouth->Generation();
                Key(BraceKey, IE_Pressed);
                Advance();
            }
            else
            {
                Phase = 8;
                Pass(TEXT("both offered, revoked, refused immediate re-entry, braced and stood up with locomotion"));
            }
        }
        break;
    case 6:
        Release(BraceKey);
        if (Age > .5f && Body->IsLaunchReady())
        {
            if (Gamepad) Key(EKeys::Gamepad_Special_Left, IE_Pressed);
            Advance();
        }
        break;
    case 7:
        if (Age > .2f && !bRescuePressed)
        {
            Key(RescueKey, IE_Pressed);
            bRescuePressed = true;
        }
        if (Age > .4f && !bRescueReleased)
        {
            Key(RescueKey, IE_Released);
            if (Gamepad) Key(EKeys::Gamepad_Special_Left, IE_Released);
            bRescueReleased = true;
        }
        if (bRescueReleased && Mouth->Generation() > RescueRound && !Body->IsDown())
        {
            Advance();
            Pass(TEXT("release priority, protected re-entry, standing and modified self-rescue"));
        }
        break;
    }
}
