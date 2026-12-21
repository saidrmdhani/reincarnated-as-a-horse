#include "Features/PaddockFlop/PaddockFlopProbe.h"
#include "Features/PaddockFlop/PaddockFlop.h"
#include "Features/PaddockMouth/PaddockMouth.h"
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
    auto* PC = CastChecked<APlayerController>(Self.GetController());
    const auto Key = [PC](FKey K, EInputEvent E)
    {
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(K, E, E == IE_Pressed ? 1 : 0));
    };
    const auto Release = [&](FKey K)
    {
        if (Gamepad && !bKeyReleased && Age > .2f)
        {
            Key(K, IE_Released);
            bKeyReleased = true;
        }
    };
    switch (Phase)
    {
    case 0:
        if (Gamepad && !bGaitSet)
        {
            Self.RequestGait(EHorseGait::Canter);
            bGaitSet = true;
        }
        if (Gamepad && Age > .2f && !bPriorityPressed)
        {
            Key(EKeys::Gamepad_FaceButton_Right, IE_Pressed);
            Key(EKeys::Gamepad_RightShoulder, IE_Pressed);
            bPriorityPressed = true;
        }
        if (Gamepad && Age > .4f && !bPriorityReleased)
        {
            Key(EKeys::Gamepad_FaceButton_Right, IE_Released);
            Key(EKeys::Gamepad_RightShoulder, IE_Released);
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
        if (Age > (Gamepad ? 1.05f : .75f))
        {
            if (Gamepad && Body->IsDown())
                return Fail(TEXT("simultaneous release and flop did not prioritize release"));
            if (Gamepad && (GaitBeforeVote != uint8(EHorseGait::Canter) || uint8(Self.Gait) != GaitBeforeVote))
                return Fail(TEXT("modified veto changed gait"));
            if (Gamepad) Key(EKeys::Gamepad_DPad_Left, IE_Pressed);
            else Body->RequestOffer();
            Advance();
        }
        break;
    case 1:
        Release(EKeys::Gamepad_DPad_Left);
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
            if (Gamepad)
            {
                Key(EKeys::Gamepad_FaceButton_Right, IE_Pressed);
                Key(EKeys::Gamepad_DPad_Right, IE_Pressed);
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
        if (Gamepad && !bKeyReleased && Age > .2f)
        {
            Key(EKeys::Gamepad_FaceButton_Right, IE_Released);
            Key(EKeys::Gamepad_DPad_Right, IE_Released);
            bKeyReleased = true;
        }
        if (Body->IsLaunchReady() || !Body->IsDown())
            return Fail(TEXT("release did not leave the rider safely limp"));
        if (Age > 1.4f && !Body->IsOffered() && !Body->Holder())
        {
            if (Gamepad) Key(EKeys::Gamepad_DPad_Right, IE_Pressed);
            else Body->RequestLaunch();
            Advance();
        }
        break;
    case 4:
        Release(EKeys::Gamepad_DPad_Right);
        if (Age > .8f && Body->IsLaunchReady())
        {
            if (Gamepad) Key(EKeys::Gamepad_RightShoulder, IE_Pressed);
            else Body->RequestFlop();
            Advance();
            Start = Self.GetActorLocation();
        }
        break;
    case 5:
        Release(EKeys::Gamepad_RightShoulder);
        if (Body->IsDown())
            return;
        Self.AddMovementInput(FVector::ForwardVector);
        // Standing revokes the previous pose and protects the rider for 0.8 s.
        if ((!Gamepad || Age > 1.1f) && !Friend->IsDown() && Self.GetActorLocation().X > Start.X + 55)
        {
            if (Gamepad)
            {
                RescueRound = Mouth->Generation();
                Key(EKeys::Gamepad_DPad_Right, IE_Pressed);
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
        Release(EKeys::Gamepad_DPad_Right);
        if (Age > .5f && Body->IsLaunchReady())
        {
            Key(EKeys::Gamepad_Special_Left, IE_Pressed);
            Advance();
        }
        break;
    case 7:
        if (Age > .2f && !bRescuePressed)
        {
            Key(EKeys::Gamepad_DPad_Right, IE_Pressed);
            bRescuePressed = true;
        }
        if (Age > .4f && !bRescueReleased)
        {
            Key(EKeys::Gamepad_DPad_Right, IE_Released);
            Key(EKeys::Gamepad_Special_Left, IE_Released);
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
