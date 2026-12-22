#include "Features/PaddockMouth/PaddockMouth.h"
#include "Features/PaddockMouth/PaddockControls.h"
#include "Features/PaddockMouth/PaddockRules.h"
#include "Features/ActNatural/ActNatural.h"
#include "Features/PaddockToys/PaddockToys.h"
#include "Features/PaddockField/PaddockField.h"
#include "Features/PaddockFlop/PaddockFlop.h"
#include "Features/PaddockExpression/PaddockExpression.h"
#include "Features/MudHoofprints/MudHoofprints.h"
#include "Features/BreakawayRope/BreakawayRope.h"
#include "Features/ConsentingPassengers/ConsentingPassengers.h"
#include "Features/ToyTrials/ToyTrials.h"
#include "Features/TrailMenu/TrailMenu.h"
#include "Pasture.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "UnrealClient.h"
#include "TimerManager.h"
#include "Misc/App.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Styling/CoreStyle.h"

bool Paddock::InputActive(AHorseRunner& Horse)
{
    auto* PC = Cast<APlayerController>(Horse.GetController());
    if (!PC || !PC->IsLocalController() || PC->bShowMouseCursor || PC->IsMoveInputIgnored())
        return false;
    const auto* Menu = Horse.GetWorld()->GetSubsystem<UTrailMenuFeature>();
    if (Menu && Menu->IsMenuOpen())
        return false;
    auto* View = Horse.GetWorld()->GetGameViewport();
    return !View || !View->Viewport || View->Viewport->HasFocus() ||
           FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")) || !FApp::CanEverRender();
}

bool Paddock::Down(AHorseRunner& Horse)
{
    auto* Body = Horse.FindComponentByClass<UPaddockFlop>();
    return Body && Body->IsDown();
}

bool Paddock::InterruptPressed(const APlayerController& Player)
{
    using PaddockControls::EAction;
    const auto& Keys = PaddockControls::Current();
    return Player.WasInputKeyJustPressed(Keys.Get(EAction::Release)) || Player.WasInputKeyJustPressed(Keys.Get(EAction::SelfRescue)) ||
           Player.WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Right) ||
           (Player.IsInputKeyDown(EKeys::Gamepad_Special_Left) && Player.WasInputKeyJustPressed(EKeys::Gamepad_DPad_Right));
}

void Paddock::Release(AHorseRunner& Horse)
{
    if (auto* Grip = Horse.FindComponentByClass<UPaddockMouth>())
        Grip->ReleaseNow();
}

uint32 Paddock::Epoch(AHorseRunner& Horse)
{
    auto* Grip = Horse.FindComponentByClass<UPaddockMouth>();
    return Grip ? Grip->Generation() : 0;
}

UPaddockMouth::UPaddockMouth()
{
    PrimaryComponentTick.bCanEverTick = true;
    SetIsReplicatedByDefault(true);
}

void UPaddockMouth::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UPaddockMouth, Target);
    DOREPLIFETIME(UPaddockMouth, Round);
    DOREPLIFETIME_CONDITION(UPaddockMouth, Ballot, COND_OwnerOnly);
}

void UPaddockMouth::EndPlay(const EEndPlayReason::Type Reason)
{
    if (GetOwner()->HasAuthority())
    {
        ReleaseNow();
        if (auto* Session = GetWorld()->GetSubsystem<UPaddockMouthFeature>())
            Session->Cancel(TEXT("Rider left. Field unchanged."));
    }
    if (Overlay && GetWorld()->GetGameViewport())
        GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(Overlay.ToSharedRef());
    Super::EndPlay(Reason);
}

void UPaddockMouth::LetGo() { ServerRelease(); }
void UPaddockMouth::Bite() { ServerBite(Round); }
void UPaddockMouth::Vote(bool bYes) { ServerVote(Round, Ballot, bYes); }
void UPaddockMouth::Rescue(bool bSelf) { ServerRescue(Round, bSelf); }

void UPaddockMouth::ReleaseNow()
{
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    if (!Horse->HasAuthority())
        return;
    AActor* Old = Target.Get();
    Target = nullptr;
    Slot = INDEX_NONE;
    NextBite = GetWorld()->GetTimeSeconds() + 0.24;
    if (IsValid(Old))
    {
        if (auto* Toy = Cast<APaddockToy>(Old))
            Toy->ReleaseGrip(Horse);
        else if (auto* Body = Old->FindComponentByClass<UPaddockFlop>(); Body && Body->Holder() == Horse)
            Body->BreakContact();
    }
    if (auto* Body = Horse->FindComponentByClass<UPaddockFlop>())
        Body->BreakContact();
}

void UPaddockMouth::ServerRelease_Implementation()
{
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    ++Round; // Reject experiment requests queued before get-free on other components.
    if (auto* Rope = Horse.FindComponentByClass<UBreakawayRopeComponent>()) Rope->ReleaseNow();
    if (auto* Riders = Horse.FindComponentByClass<UConsentingPassengersComponent>()) Riders->ReleaseNow();
    if (auto* Trial = Horse.FindComponentByClass<UTrialInteractionComponent>()) Trial->ReleaseNow();
    ReleaseNow();
}

void UPaddockMouth::PrepareRescue()
{
    if (!GetOwner()->HasAuthority()) return;
    ++Round;
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    if (auto* Rope = Horse.FindComponentByClass<UBreakawayRopeComponent>()) Rope->ReleaseNow();
    if (auto* Riders = Horse.FindComponentByClass<UConsentingPassengersComponent>()) Riders->ReleaseNow(false);
    if (auto* Trial = Horse.FindComponentByClass<UTrialInteractionComponent>()) Trial->ReleaseNow();
    ReleaseNow();
}

void UPaddockMouth::ServerBite_Implementation(uint32 AtRound)
{
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    const double Now = GetWorld()->GetTimeSeconds();
    if (AtRound != Round)
        return;
    // Target is authoritative. Two quick taps can arrive before the first
    // grip replicates back to the rider, so resolve each toggle on the server.
    if (Target)
        return ReleaseNow();
    if (Now < NextBite || Paddock::Down(Horse))
        return;
    NextBite = Now + 0.25;
    if (auto* Voice = Horse.FindComponentByClass<UPaddockExpressionComponent>(); Voice && Voice->Calling())
        return Notice(TEXT("Finish calling first."));
    FindGrip(Horse);
}

void UPaddockMouth::FindGrip(AHorseRunner& Horse)
{
    const FVector At = Horse.GetActorLocation(), Forward = Horse.GetActorForwardVector();
    const FVector Muzzle = Paddock::Mouth(At, Forward);
    struct FCandidate
    {
        AActor* Actor;
        int32 Grip;
        FVector Point;
        double Score;
    };
    TArray<FCandidate, TInlineAllocator<16>> Candidates;
    auto Consider = [&](AActor* Actor, int32 Index, FVector Location)
    {
        const double Score = FVector::DistSquared(Muzzle, Location);
        if (Paddock::Reachable(Location - At, Forward))
            Candidates.Add({Actor, Index, Location, Score});
    };
    for (TActorIterator<APaddockToy> It(GetWorld()); It; ++It)
        for (int32 I = 0; I < It->GripCount(); ++I)
            Consider(*It, I, It->GripPoint(I));
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        if (*It != &Horse)
            if (auto* Body = It->FindComponentByClass<UPaddockFlop>(); Body && Body->IsOffered())
                Consider(*It, 0, It->GetActorLocation() - 132 * It->GetActorForwardVector());
    if (Candidates.IsEmpty())
        return Notice(TEXT("Bring your nose closer to a grip."));
    // Keep the existing nearest-grip preference and rejection ordering, but do
    // not let one blocked or occupied grip hide another usable one nearby.
    Candidates.StableSort([](const FCandidate& A, const FCandidate& B) { return A.Score < B.Score; });
    const TCHAR* FirstRefusal = nullptr;
    for (const FCandidate& Candidate : Candidates)
    {
        FCollisionQueryParams Query(SCENE_QUERY_STAT(PaddockBite), false, &Horse);
        Query.AddIgnoredActor(Candidate.Actor);
        if (GetWorld()->SweepTestByChannel(At, Candidate.Point, FQuat::Identity, ECC_Pawn, FCollisionShape::MakeSphere(6), Query))
        {
            if (!FirstRefusal)
                FirstRefusal = TEXT("Something is in the way.");
            continue;
        }
        if (auto* Toy = Cast<APaddockToy>(Candidate.Actor))
        {
            if (!Toy->TakeGrip(Candidate.Grip, &Horse))
            {
                if (!FirstRefusal)
                    FirstRefusal = TEXT("That grip is taken.");
                continue;
            }
        }
        else
        {
            auto* Body = Candidate.Actor->FindComponentByClass<UPaddockFlop>();
            if (!Body || !Body->TryTow(&Horse))
            {
                if (!FirstRefusal)
                    FirstRefusal = TEXT("That tail is unavailable.");
                continue;
            }
        }
        Target = Candidate.Actor;
        Slot = Candidate.Grip;
        return;
    }
    Notice(FirstRefusal ? FirstRefusal : TEXT("Bring your nose closer to a grip."));
}

void UPaddockMouth::Drive(AHorseRunner& Horse)
{
    if (!IsValid(Target.Get()) || Paddock::Down(Horse))
        return ReleaseNow();
    const FVector Muzzle = Paddock::Mouth(Horse.GetActorLocation(), Horse.GetActorForwardVector());
    if (auto* Toy = Cast<APaddockToy>(Target.Get()))
    {
        if (Toy->Holder(Slot) != &Horse || FVector::DistSquared(Muzzle, Toy->GripPoint(Slot)) > FMath::Square(345.))
            return ReleaseNow();
        FCollisionQueryParams Query(SCENE_QUERY_STAT(PaddockHold), false, &Horse);
        Query.AddIgnoredActor(Toy);
        if (GetWorld()->LineTraceTestByChannel(Horse.GetActorLocation(), Toy->GripPoint(Slot), ECC_Pawn, Query))
            return ReleaseNow();
        Toy->DriveGrip(&Horse, Muzzle);
        return;
    }
    auto* Body = Target->FindComponentByClass<UPaddockFlop>();
    if (!Body || Body->Holder() != &Horse)
        ReleaseNow();
}

void UPaddockMouth::ServerRescue_Implementation(uint32 AtRound, bool bSelf)
{
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    if (AtRound != Round || !GetWorld()->GetSubsystem<UPaddockFieldFeature>())
        return;
    if (bSelf)
    {
        PrepareRescue();
        if (auto* Voice = Horse.FindComponentByClass<UPaddockExpressionComponent>())
            Voice->ResetActions();
        if (auto* Body = Horse.FindComponentByClass<UPaddockFlop>())
            Body->Rescue();
        UPaddockFieldFeature::Rescue(Horse);
        return;
    }
    if (GetWorld()->GetTimeSeconds() < NextRescue || Paddock::Down(Horse))
        return;
    NextRescue = GetWorld()->GetTimeSeconds() + 1;
    APaddockToy* Nearest = nullptr;
    double Distance = 500;
    for (TActorIterator<APaddockToy> It(GetWorld()); It; ++It)
    {
        const double D = Horse.GetDistanceTo(*It);
        if (D < Distance)
        {
            Nearest = *It;
            Distance = D;
        }
    }
    Notice(Nearest && Nearest->Rescue() ? TEXT("Toy recovered.") : TEXT("Move close and clear the toy first."));
}

void UPaddockMouth::ServerVote_Implementation(uint32 AtRound, uint32 Poll, bool bYes)
{
    if (AtRound == Round && GetWorld()->GetSubsystem<UPaddockFieldFeature>())
        if (auto* Session = GetWorld()->GetSubsystem<UPaddockMouthFeature>())
            Session->CastVote(*this, Poll, bYes);
}

void UPaddockMouth::Notice_Implementation(const FString& Text, float Duration)
{
    Message = Text;
    Until = GetWorld()->GetTimeSeconds() + Duration;
}

void UPaddockMouth::UpdateHud()
{
    auto* View = GetWorld()->GetGameViewport();
    if (!View || !FApp::CanEverRender())
        return;
    FString Text;
    if (bActive)
    {
        using PaddockControls::EAction;
        const auto Key = [](EAction Action) -> const FString& { return PaddockControls::Display(Action); };
        const bool Gamepad = CastChecked<AHorseRunner>(GetOwner())->RidingInput.Gamepad;
        auto* Body = GetOwner()->FindComponentByClass<UPaddockFlop>();
        if (Ballot)
            Text = Message + (Gamepad ? TEXT("    View + Up   Agree      View + Down   Veto") :
                FString::Printf(TEXT("    %s   Agree      %s   Veto"), *Key(EAction::Reset), *Key(EAction::Veto)));
        else if (bGuide)
        {
            Text = Gamepad
                ? TEXT("PADDOCK     /     LEFT STICK CLICK TO HIDE\n\nTRIGGERS     Look left / right     LEFT SHOULDER     Call · hold for longer\nLEFT BUTTON     Bite / drop         RIGHT BUTTON     Get free\nTOP BUTTON       Kick behind        RIGHT SHOULDER     Flop / stand\nD-PAD LEFT       Offer tail            D-PAD RIGHT     Brace for launch\nHOLD VIEW + D-PAD:   RIGHT   Return to safety     LEFT   Recover toy\nUP   Reset field / agree             DOWN   Veto reset")
                : FString::Printf(TEXT("PADDOCK     /     %s to hide\n\n%s / %s   Look left / right       %s   Call · hold for longer\n%s   Bite / drop       %s   Get free\n%s   Kick behind       %s   Flop / stand\n%s   Offer tail       %s   Brace for launch\n%s   Return to safety       %s   Recover nearby toy\n%s   Reset / agree       %s   Veto reset"),
                    *Key(EAction::Guide), *Key(EAction::LookLeft), *Key(EAction::LookRight), *Key(EAction::Call),
                    *Key(EAction::Bite), *Key(EAction::Release), *Key(EAction::Kick), *Key(EAction::Flop),
                    *Key(EAction::Tail), *Key(EAction::Brace), *Key(EAction::SelfRescue), *Key(EAction::ToyRescue),
                    *Key(EAction::Reset), *Key(EAction::Veto));
            if (GetOwner()->FindComponentByClass<UBreakawayRopeComponent>())
                Text += Gamepad ? TEXT("\nHOLD VIEW: LEFT BUTTON   Rope end   TOP BUTTON   Self   LEFT SHOULDER   Rope offer") : TEXT("\n,   Select nearby rope end       .   Select self       /   Offer / withdraw");
            if (GetOwner()->FindComponentByClass<UConsentingPassengersComponent>())
                Text += Gamepad ? TEXT("\nHOLD VIEW: RIGHT SHOULDER   Offer ride   LEFT STICK CLICK   Join / leave") : TEXT("\n[   Offer / withdraw a ride       ]   Join / leave");
            if (GetOwner()->FindComponentByClass<UTrialInteractionComponent>())
                Text += Gamepad ? TEXT("\nHOLD VIEW + RIGHT TRIGGER   Use held toy") : TEXT("\n;   Use held toy");
            if (GetOwner()->FindComponentByClass<UActNatural>())
                Text += Gamepad ? FString(TEXT("\nHOLD VIEW + LEFT TRIGGER   Act natural")) : FString::Printf(TEXT("\n%s   Act natural"), *Key(EAction::ActNatural));
        }
        else if (GetWorld()->GetTimeSeconds() < Until)
            Text = Message;
        else if (const auto* Natural = GetOwner()->FindComponentByClass<UActNatural>(); Natural && !Natural->Feedback().IsEmpty())
            Text = Natural->Feedback();
        else if (const auto* RopeNote = GetOwner()->FindComponentByClass<UBreakawayRopeComponent>(); RopeNote && !RopeNote->Feedback().IsEmpty())
            Text = RopeNote->Feedback();
        else if (const auto* Trial = GetOwner()->FindComponentByClass<UTrialInteractionComponent>(); Trial && !Trial->Feedback().IsEmpty())
            Text = Trial->Feedback();
        else if (Body && Body->IsDown())
        {
            if (Body->Holder())
                Text = Gamepad ? TEXT("Being towed      RIGHT BUTTON   Let go      RIGHT SHOULDER   Stand") :
                    FString::Printf(TEXT("Being towed      %s   Let go      %s   Stand"), *Key(EAction::Release), *Key(EAction::Flop));
            else if (Body->IsOffered() || Body->IsLaunchReady())
                Text = Body->IsOffered() ? (Gamepad ? TEXT("Tail offered      RIGHT BUTTON   Withdraw") : FString::Printf(TEXT("Tail offered      %s   Withdraw"), *Key(EAction::Release)))
                                         : (Gamepad ? TEXT("Ready for launch      RIGHT BUTTON   Withdraw") : FString::Printf(TEXT("Ready for launch      %s   Withdraw"), *Key(EAction::Release)));
            else
                Text = Gamepad ? TEXT("RIGHT SHOULDER   Stand      VIEW + D-PAD RIGHT   Return to safety") :
                    FString::Printf(TEXT("%s   Stand      %s   Return to safety"), *Key(EAction::Flop), *Key(EAction::SelfRescue));
        }
        else if (Target)
            Text = Gamepad ? TEXT("LEFT BUTTON   Drop      RIGHT BUTTON   Get free") :
                FString::Printf(TEXT("%s   Drop      %s   Get free"), *Key(EAction::Bite), *Key(EAction::Release));
        else if (const auto* Riders = GetOwner()->FindComponentByClass<UConsentingPassengersComponent>(); Riders && Riders->CarrierHorse())
            Text = Gamepad ? TEXT("RIGHT BUTTON   Leave ride") : FString::Printf(TEXT("]   Leave ride      %s   Get free"), *Key(EAction::Release));
        else if (const auto* Offering = GetOwner()->FindComponentByClass<UConsentingPassengersComponent>(); Offering && Offering->IsOffering())
            Text = Gamepad ? TEXT("Ride offered      VIEW + RIGHT SHOULDER   Withdraw      RIGHT BUTTON   Get free") : FString::Printf(TEXT("Ride offered      [   Withdraw      %s   Get free"), *Key(EAction::Release));
        else if (const auto* Rope = GetOwner()->FindComponentByClass<UBreakawayRopeComponent>(); Rope && Rope->HasPending())
            Text = Gamepad ? TEXT("Rope end selected      VIEW + LEFT / TOP BUTTON   Select the other end      RIGHT BUTTON   Cancel") : FString::Printf(TEXT("Rope end selected      , or .   Select the other end      %s   Cancel"), *Key(EAction::Release));
        else if (const auto* RopeOffer = GetOwner()->FindComponentByClass<UBreakawayRopeComponent>(); RopeOffer && RopeOffer->IsOffering())
            Text = Gamepad ? TEXT("Rope offer open      VIEW + LEFT SHOULDER   Withdraw      RIGHT BUTTON   Get free") : FString::Printf(TEXT("Rope offer open      /   Withdraw      %s   Get free"), *Key(EAction::Release));
    }
    if (LastText == Text)
        return;
    LastText = Text;
    if (!Overlay)
    {
        Overlay = SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(FMargin(0, 0, 0, 60))
            [SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
            .BorderBackgroundColor(FLinearColor(0.023f, 0.035f, 0.029f, 0.94f)).Padding(FMargin(22, 12))
            [SAssignNew(Label, STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 15))
             .ColorAndOpacity(FLinearColor(1.f, 0.89f, 0.65f))]];
        View->AddViewportWidgetContent(Overlay.ToSharedRef(), 45);
    }
    Label->SetText(FText::FromString(Text));
    Overlay->SetVisibility(Text.IsEmpty() ? EVisibility::Collapsed : EVisibility::HitTestInvisible);
}

void UPaddockMouth::TickComponent(float Dt, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Dt, Type, Tick);
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    if (Horse.HasAuthority() && Slot != INDEX_NONE)
        Drive(Horse);
    if (!Horse.IsLocallyControlled())
        return;
    const bool Active = Paddock::InputActive(Horse);
    if (bActive && !Active)
    {
        LetGo();
        bGuide = false;
    }
    bActive = Active;
    if (Active)
    {
        auto* PC = CastChecked<APlayerController>(Horse.GetController());
        auto Press = [PC](FKey Key) { return PC->WasInputKeyJustPressed(Key); };
        using PaddockControls::EAction;
        const auto& Keys = PaddockControls::Current();
        for (int32 I = 0; I < PaddockControls::Count; ++I)
            if (Press(Keys.Get(EAction(I))))
                Horse.RidingInput.Gamepad = false;
        const bool Modifier = PC->IsInputKeyDown(EKeys::Gamepad_Special_Left);
        if (Press(EKeys::Comma) || Press(EKeys::Period) || Press(EKeys::Slash) || Press(EKeys::Semicolon) ||
            Press(EKeys::LeftBracket) || Press(EKeys::RightBracket))
            Horse.RidingInput.Gamepad = false;
        if (Modifier && (Press(EKeys::Gamepad_FaceButton_Left) || Press(EKeys::Gamepad_FaceButton_Top) ||
                         Press(EKeys::Gamepad_LeftShoulder) || Press(EKeys::Gamepad_RightShoulder) ||
                         Press(EKeys::Gamepad_LeftThumbstick) || Press(EKeys::Gamepad_RightTrigger) || Press(EKeys::Gamepad_LeftTrigger)))
            Horse.RidingInput.Gamepad = true;
        auto* Rope = Horse.FindComponentByClass<UBreakawayRopeComponent>();
        auto* Riders = Horse.FindComponentByClass<UConsentingPassengersComponent>();
        auto* Trial = Horse.FindComponentByClass<UTrialInteractionComponent>();
        const bool Interrupt = Paddock::InterruptPressed(*PC);
        if (Rope && !Interrupt)
        {
            if (Press(EKeys::Comma) || (Modifier && Press(EKeys::Gamepad_FaceButton_Left))) Rope->SelectNearest();
            else if (Press(EKeys::Period) || (Modifier && Press(EKeys::Gamepad_FaceButton_Top))) Rope->SelectSelf();
            else if (Press(EKeys::Slash) || (Modifier && Press(EKeys::Gamepad_LeftShoulder))) Rope->ToggleConsent();
        }
        if (Riders && !Interrupt)
        {
            if (Press(EKeys::LeftBracket) || (Modifier && Press(EKeys::Gamepad_RightShoulder))) Riders->ToggleOffer();
            else if (Press(EKeys::RightBracket) || (Modifier && Press(EKeys::Gamepad_LeftThumbstick))) Riders->ToggleJoin();
        }
        if (Trial && !Interrupt && (Press(EKeys::Semicolon) || (Modifier && Press(EKeys::Gamepad_RightTrigger))))
            Trial->Use();
        if (Press(Keys.Get(EAction::Guide)) || ((!Modifier || !Riders) && Press(EKeys::Gamepad_LeftThumbstick)))
            bGuide = !bGuide;
        if (Press(Keys.Get(EAction::Release)) || Press(EKeys::Gamepad_FaceButton_Right))
        {
            LetGo();
        }
        else if (Press(Keys.Get(EAction::SelfRescue)) || (Modifier && Press(EKeys::Gamepad_DPad_Right)))
        {
            Rescue(true);
        }
        else if (Press(Keys.Get(EAction::Bite)) || ((!Modifier || !Rope) && Press(EKeys::Gamepad_FaceButton_Left)))
            Bite();
        else if (Press(Keys.Get(EAction::ToyRescue)) || (Modifier && Press(EKeys::Gamepad_DPad_Left)))
            Rescue(false);
        if (Press(Keys.Get(EAction::Veto)) || (Modifier && Press(EKeys::Gamepad_DPad_Down)))
            Vote(false);
        else if (Press(Keys.Get(EAction::Reset)) || (Modifier && Press(EKeys::Gamepad_DPad_Up)))
            Vote(true);
    }
    UpdateHud();
}

void UPaddockMouthFeature::HorseReady(AHorseRunner& Horse)
{
    if (Horse.HasAuthority() && APastureState::UsesBuiltInArena(GetWorld()->GetMapName()))
    {
        Cancel(TEXT("Rider joined. Field unchanged."));
        AddReplicatedComponent<UPaddockMouth>(Horse);
    }
}

void UPaddockMouthFeature::Deinitialize()
{
    GetWorld()->GetTimerManager().ClearTimer(Expiry);
    Super::Deinitialize();
}

void UPaddockMouthFeature::Expire()
{
    Cancel(TEXT("Reset timed out. Field unchanged."));
}

void UPaddockMouthFeature::Cancel(const FString& Reason)
{
    if (Roster.IsEmpty())
        return;
    GetWorld()->GetTimerManager().ClearTimer(Expiry);
    for (auto Member : Roster)
        if (Member.IsValid())
        {
            Member->Ballot = 0;
            Member->Notice(Reason);
        }
    Roster.Reset();
    Pending.Reset();
    NextVote = GetWorld()->GetTimeSeconds() + 3;
}

void UPaddockMouthFeature::CastVote(UPaddockMouth& Voter, uint32 Poll, bool bYes)
{
    if (Roster.IsEmpty())
    {
        if (Poll || !bYes || GetWorld()->GetTimeSeconds() < NextVote)
            return;
        for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        {
            if (!It->IsPlayerControlled())
                continue;
            auto* Member = It->FindComponentByClass<UPaddockMouth>();
            if (!Member)
                return Cancel(TEXT("Waiting for riders."));
            Roster.Add(Member);
            Pending.Add(Member);
        }
        if (!Pending.Contains(&Voter))
            return Cancel(TEXT("Riders changed."));
        ++Serial;
        GetWorld()->GetTimerManager().SetTimer(Expiry, this, &UPaddockMouthFeature::Expire, 10.f);
    }
    else if (Poll != Serial || !Roster.Contains(&Voter))
        return;
    if (!bYes)
        return Cancel(TEXT("Reset declined. Field unchanged."));
    if (!Pending.Remove(&Voter))
        return;
    if (Pending.IsEmpty())
        return Restore();
    for (auto Member : Roster)
        if (Member.IsValid())
        {
            Member->Ballot = Serial;
            Member->Notice(FString::Printf(TEXT("Reset the field?   %d / %d"), Roster.Num() - Pending.Num(), Roster.Num()), 10);
        }
}

void UPaddockMouthFeature::Restore()
{
    for (auto Member : Roster)
        if (!Member.IsValid() || !CastChecked<AHorseRunner>(Member->GetOwner())->IsPlayerControlled())
            return Cancel(TEXT("Riders changed. Field unchanged."));
    // Break every link before moving either endpoint. Invalidate queued requests first.
    UBreakawayRopeFeature::ReleaseAll(*GetWorld());
    for (auto Member : Roster)
    {
        ++Member->Round;
        Member->ReleaseNow();
        if (auto* Riders = Member->GetOwner()->FindComponentByClass<UConsentingPassengersComponent>())
            Riders->ReleaseNow(false);
        if (auto* Trial = Member->GetOwner()->FindComponentByClass<UTrialInteractionComponent>())
            Trial->ReleaseNow();
        if (auto* Voice = Member->GetOwner()->FindComponentByClass<UPaddockExpressionComponent>())
            Voice->ResetActions();
        if (auto* Body = Member->GetOwner()->FindComponentByClass<UPaddockFlop>())
            Body->Rescue();
    }
    for (auto Member : Roster)
        UPaddockFieldFeature::Rescue(*CastChecked<AHorseRunner>(Member->GetOwner()));
    UMudHoofprintsFeature::ResetField(*GetWorld());
    for (TActorIterator<APaddockToy> It(GetWorld()); It; ++It)
        It->ResetToy();
    Cancel(TEXT("Field reset."));
}
