#include "Features/PaddockMouth/PaddockMouth.h"
#include "Features/PaddockMouth/PaddockRules.h"
#include "Features/PaddockToys/PaddockToys.h"
#include "Features/PaddockField/PaddockField.h"
#include "Features/PaddockFlop/PaddockFlop.h"
#include "Features/PaddockExpression/PaddockExpression.h"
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
    return Player.WasInputKeyJustPressed(EKeys::X) || Player.WasInputKeyJustPressed(EKeys::R) ||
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

void UPaddockMouth::ServerRelease_Implementation() { ReleaseNow(); }

void UPaddockMouth::ServerBite_Implementation(uint32 AtRound)
{
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    const double Now = GetWorld()->GetTimeSeconds();
    if (AtRound != Round || Target || Now < NextBite || Paddock::Down(Horse))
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
    double Best = TNumericLimits<double>::Max();
    AActor* Candidate = nullptr;
    int32 Grip = INDEX_NONE;
    FVector Point = FVector::ZeroVector;
    auto Consider = [&](AActor* Actor, int32 Index, FVector Location)
    {
        const double Score = FVector::DistSquared(Muzzle, Location);
        if (Paddock::Reachable(Location - At, Forward) && Score < Best)
        {
            Best = Score;
            Candidate = Actor;
            Point = Location;
            Grip = Index;
        }
    };
    for (TActorIterator<APaddockToy> It(GetWorld()); It; ++It)
        for (int32 I = 0; I < It->GripCount(); ++I)
            Consider(*It, I, It->GripPoint(I));
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        if (*It != &Horse)
            if (auto* Body = It->FindComponentByClass<UPaddockFlop>(); Body && Body->IsOffered())
                Consider(*It, 0, It->GetActorLocation() - 132 * It->GetActorForwardVector());
    if (!Candidate)
        return Notice(TEXT("Bring your nose closer to a grip."));
    FCollisionQueryParams Query(SCENE_QUERY_STAT(PaddockBite), false, &Horse);
    Query.AddIgnoredActor(Candidate);
    if (GetWorld()->SweepTestByChannel(At, Point, FQuat::Identity, ECC_Pawn, FCollisionShape::MakeSphere(6), Query))
        return Notice(TEXT("Something is in the way."));
    if (auto* Toy = Cast<APaddockToy>(Candidate))
    {
        if (!Toy->TakeGrip(Grip, &Horse))
            return Notice(TEXT("That grip is taken."));
    }
    else
    {
        auto* Body = Candidate->FindComponentByClass<UPaddockFlop>();
        if (!Body || !Body->TryTow(&Horse))
            return Notice(TEXT("That tail is unavailable."));
    }
    Target = Candidate;
    Slot = Grip;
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
        ReleaseNow();
        ++Round;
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
        const bool Gamepad = CastChecked<AHorseRunner>(GetOwner())->RidingInput.Gamepad;
        auto* Body = GetOwner()->FindComponentByClass<UPaddockFlop>();
        if (Ballot)
            Text = Message + (Gamepad ? TEXT("    View + Up   Agree      View + Down   Veto") : TEXT("    Home   Agree      End   Veto"));
        else if (bGuide)
            Text = Gamepad
                ? TEXT("PADDOCK     /     LEFT STICK CLICK TO HIDE\n\nTRIGGERS     Look left / right     LEFT SHOULDER     Call · hold for longer\nLEFT BUTTON     Bite / drop         RIGHT BUTTON     Get free\nTOP BUTTON       Kick behind        RIGHT SHOULDER     Flop / stand\nD-PAD LEFT       Offer tail            D-PAD RIGHT     Brace for launch\nHOLD VIEW + D-PAD:   RIGHT   Return to safety     LEFT   Recover toy\nUP   Reset field / agree             DOWN   Veto reset")
                : TEXT("PADDOCK     /     F1 to hide\n\nQ  E     Look left or right       N     Call · hold for a longer breath\nG         Bite or drop               X     Get free\nV         Kick behind               F     Flop or stand\nT         Offer tail                    Y     Brace for launch\nR         Return to safety         U     Recover nearby toy\nHome   Reset field                 End   Veto reset");
        else if (GetWorld()->GetTimeSeconds() < Until)
            Text = Message;
        else if (Body && Body->IsDown())
        {
            if (Body->Holder())
                Text = Gamepad ? TEXT("Being towed      RIGHT BUTTON   Let go      RIGHT SHOULDER   Stand") : TEXT("Being towed      X   Let go      F   Stand");
            else if (Body->IsOffered() || Body->IsLaunchReady())
                Text = Body->IsOffered() ? (Gamepad ? TEXT("Tail offered      RIGHT BUTTON   Withdraw") : TEXT("Tail offered      X   Withdraw"))
                                         : (Gamepad ? TEXT("Ready for launch      RIGHT BUTTON   Withdraw") : TEXT("Ready for launch      X   Withdraw"));
            else
                Text = Gamepad ? TEXT("RIGHT SHOULDER   Stand      VIEW + D-PAD RIGHT   Return to safety") : TEXT("F   Stand      R   Return to safety");
        }
        else if (Target)
            Text = Gamepad ? TEXT("LEFT BUTTON   Drop      RIGHT BUTTON   Get free") : TEXT("G   Drop      X   Get free");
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
        const bool Modifier = PC->IsInputKeyDown(EKeys::Gamepad_Special_Left);
        if (Press(EKeys::F1) || Press(EKeys::Gamepad_LeftThumbstick))
            bGuide = !bGuide;
        if (Press(EKeys::X) || Press(EKeys::Gamepad_FaceButton_Right))
            LetGo();
        else if (Press(EKeys::R) || (Modifier && Press(EKeys::Gamepad_DPad_Right)))
            Rescue(true);
        else if (Press(EKeys::G) || Press(EKeys::Gamepad_FaceButton_Left))
        {
            if (Target)
                LetGo();
            else
                Bite();
        }
        else if (Press(EKeys::U) || (Modifier && Press(EKeys::Gamepad_DPad_Left)))
            Rescue(false);
        if (Press(EKeys::End) || (Modifier && Press(EKeys::Gamepad_DPad_Down)))
            Vote(false);
        else if (Press(EKeys::Home) || (Modifier && Press(EKeys::Gamepad_DPad_Up)))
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
    for (auto Member : Roster)
    {
        ++Member->Round;
        Member->ReleaseNow();
        if (auto* Voice = Member->GetOwner()->FindComponentByClass<UPaddockExpressionComponent>())
            Voice->ResetActions();
        if (auto* Body = Member->GetOwner()->FindComponentByClass<UPaddockFlop>())
            Body->Rescue();
    }
    for (auto Member : Roster)
        UPaddockFieldFeature::Rescue(*CastChecked<AHorseRunner>(Member->GetOwner()));
    for (TActorIterator<APaddockToy> It(GetWorld()); It; ++It)
        It->ResetToy();
    Cancel(TEXT("Field reset."));
}
