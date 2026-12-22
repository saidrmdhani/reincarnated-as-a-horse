#include "Features/TrailMenu/TrailMenu.h"
#include "Algo/IndexOf.h"
#include "Foundation/RidingInput.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/InputComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/PendingNetGame.h"
#include "Engine/World.h"
#include "Features/GameFeelFeedback/FeedbackPolicy.h"
#include "Features/HorseStyles/HorseLookComponent.h"
#include "Features/HorseStyles/HorseStyles.h"
#include "Features/HorseStyles/RebirthOffice.h"
#include "Features/PaddockMouth/PaddockControls.h"
#include "Features/RideNaqeeb/RidingFeel.h"
#include "Features/TrailMenu/FieldRides.h"
#include "Fonts/CompositeFont.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/GameUserSettings.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "IPAddress.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Rendering/DrawElements.h"
#include "SocketSubsystem.h"
#include "TimerManager.h"
#include "UnrealClient.h"
#include "Widgets/SLeafWidget.h"

namespace TrailMenu
{
const FLinearColor Lime(.63f, 1.f, .003f);
const FLinearColor Dim(1, 1, 1, .62f);
const FLinearColor Panel(0, .006f, .005f, .78f);
constexpr double NoticeLife = 4.2, ChipLife = 12, JoinTimeout = 20;
constexpr int32 FrameLimits[] = {30, 60, 120, 0};
constexpr int32 DefaultFrameLimitIndex = 2;
constexpr TCHAR GraphicsPrefs[] = TEXT("TrailMenu.Graphics");
constexpr TCHAR HasFrameLimitChoice[] = TEXT("HasFrameLimitChoice");

void ApplyFrameLimitDefault()
{
    auto* Settings = UGameUserSettings::GetGameUserSettings();
    if (!Settings || !FApp::CanEverRender() || Settings->GetFrameRateLimit() > 0)
        return;
    bool bChoseLimit = false;
    GConfig->GetBool(GraphicsPrefs, HasFrameLimitChoice, bChoseLimit, GGameUserSettingsIni);
    if (bChoseLimit)
        return;
    // Older profiles saved Unreal's previous default of zero. Upgrade those without replacing
    // an explicit Unlimited choice or a command-line performance override.
    Settings->SetFrameRateLimit(FrameLimits[DefaultFrameLimitIndex]);
    const IConsoleVariable* Limit = IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS"));
    if (Limit && (Limit->GetFlags() & ECVF_SetByMask) < ECVF_SetByCommandline)
        GEngine->SetMaxFPS(Settings->GetFrameRateLimit());
}

void ChangeFrameLimit(UGameUserSettings& Settings, int32 Delta)
{
    const int32 Current = Algo::IndexOf(FrameLimits, FMath::RoundToInt(Settings.GetFrameRateLimit()));
    const int32 Index = Current == INDEX_NONE ? DefaultFrameLimitIndex : Current;
    const int32 Count = UE_ARRAY_COUNT(FrameLimits);
    Settings.SetFrameRateLimit(FrameLimits[(Index + Delta + Count) % Count]);
    GConfig->SetBool(GraphicsPrefs, HasFrameLimitChoice, true, GGameUserSettingsIni);
}

FExit& LastExit()
{
    static FExit Exit;
    return Exit;
}

// The join in progress, kept across the reload a failed join causes.
struct FAttempt
{
    bool bActive = false;
    bool bHosting = false;
    FString Target;
    EFailure Failure = EFailure::None;
    FString Status;
    double When = 0;
};
FAttempt& Attempt()
{
    static FAttempt A;
    return A;
}

// The code or address this rider last rode to, for invites and RIDE BACK.
FString& Joined()
{
    static FString Target;
    return Target;
}

bool Flag(const TCHAR* Name)
{
#if UE_BUILD_SHIPPING
    return false;
#else
    return FParse::Param(FCommandLine::Get(), Name);
#endif
}

// Review only: draw the guest's versions of the field pages on the host.
bool bReviewGuest = false;

const TCHAR* Quip(int32 Row, int32 Horses, bool bOnline, bool bRegistered)
{
    switch (Row)
    {
    case 0:
        return TEXT("PINE VALLEY. PINES, A LAKE AND ROOM TO GALLOP.");
    case 1:
        return TEXT("NAME IT SOMETHING FRIENDS CAN SHOUT ACROSS A VALLEY.");
    case 2:
        return Horses <= 2   ? TEXT("TWO HORSES. COSY. SOME WOULD SAY CRAMPED.")
               : Horses == 3 ? TEXT("THREE HORSES. ONE ALWAYS WANDERS OFF.")
                             : TEXT("FOUR HORSES IS A HERD. FIVE IS A FIRE HAZARD.");
    case 3:
        return bOnline       ? TEXT("A CODE APPEARS WHEN THE GATE OPENS. GIVE IT TO FRIENDS, NOT GOATS.")
               : bRegistered ? TEXT("NO CODES UNTIL .ENV.EOS IS ADDED. SEE THE README. FRIENDS USE YOUR ADDRESS.")
                             : TEXT("NO ONLINE PLAY HERE. FRIENDS RIDE IN BY ADDRESS.");
    default:
        return TEXT("THE FORM WILL WAIT. FORMS ARE PATIENT.");
    }
}
} // namespace TrailMenu

class STrailMenu final : public SLeafWidget
{
    using EPage = TrailMenu::EPage;
    enum class EKind : uint8
    {
        Big,
        Field,
        Input,
        Act,
        Entry
    };
    struct FRow
    {
        FString Id;
        EKind Kind = EKind::Big;
        bool bGap = false;
        int32 Rider = INDEX_NONE;
    };
    struct FSlot
    {
        float Y, H, W;
    };

  public:
    SLATE_BEGIN_ARGS(STrailMenu)
    {
    }
    SLATE_END_ARGS()
    void Construct(const FArguments&, UTrailMenuFeature* Owner, APlayerController* PC, bool Title)
    {
        Feature = Owner;
        Player = PC;
        Root = Title ? EPage::Title : EPage::Session;
        Font = MakeShared<FStandaloneCompositeFont>(NAME_None,
                                                    FPaths::ProjectContentDir() / TEXT("Features/TrailMenu/Anton.ttf"),
                                                    EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
        FieldName = Owner->SuggestedFieldName();
        Show(Root);
    }
    bool SupportsKeyboardFocus() const override
    {
        return true;
    }
    FVector2D ComputeDesiredSize(float) const override
    {
        return FVector2D(1600, 900);
    }
    bool IsTitle() const
    {
        return Root == EPage::Title;
    }
    EPage GetPage() const
    {
        return Page;
    }
    bool RejectedAddress() const
    {
        return Page == EPage::Join && !Message.IsEmpty() && Typed.IsEmpty();
    }
#if !UE_BUILD_SHIPPING
    bool HasSelectedRow(const TCHAR* Id) const
    {
        return Rows.IsValidIndex(Selected) && Rows[Selected].Id == Id;
    }
    bool JoinCorrectionState(const FString& Value, bool bError) const
    {
        return Page == EPage::Join && Typed == Value && (!Message.IsEmpty() == bError) &&
               HasSelectedRow(TEXT("TYPED"));
    }
#endif
    void Failed(TrailMenu::EFailure Failure, const FString& Status)
    {
        FailCopy = TrailMenu::FailureCopy(Failure, Target, Status);
        // Online play is installed but has no keys yet.
        if (Failure == TrailMenu::EFailure::NotSetUp && FFieldRides::Get().Registered())
            FailCopy.Detail = TEXT("ADD .ENV.EOS AND RESTART. SEE THE README.");
        Retry = FailCopy.bRetry ? (Failure == TrailMenu::EFailure::OpenFailed ? TEXT("OPEN") : TEXT("JOIN")) : TEXT("");
        AddressNext = Failure == TrailMenu::EFailure::NotSetUp;
        Show(EPage::Failed);
    }
    void Type(const FString& Text, bool bReplace = false)
    {
        if (bReplace)
            Typed.Empty();
        for (TCHAR C : Text)
            OnChar(C);
    }
    void SetTarget(const FString& To)
    {
        Target = To;
    }
    void Select(const FString& Id)
    {
        Selected = FMath::Max(0, Rows.IndexOfByPredicate([&](const FRow& R) { return R.Id == Id; }));
    }
    void SelectRider(bool bOther)
    {
        for (int I = 0; I < Rows.Num(); ++I)
            if (Rows[I].Kind == EKind::Entry && Herd.IsValidIndex(Rows[I].Rider) && Herd[Rows[I].Rider].bYou != bOther)
            {
                Selected = I;
                return;
            }
    }
    void Show(EPage Next)
    {
        if (!Feature.IsValid())
            return;
        Page = Next;
        Selected = 0;
        bCaptureKey = false;
        bConfirmReset = false;
        Message.Empty();
        Rows.Reset();
        const bool bField = Feature->InField();
        auto Add = [&](const TCHAR* Id, EKind Kind = EKind::Big, bool bGap = false)
        { Rows.Add({Id, Kind, bGap}); };
        switch (Page)
        {
        case EPage::Title:
            Add(TEXT("RIDE ALONE"));
            Add(TEXT("OPEN A FIELD"));
            Add(TEXT("JOIN FRIENDS"));
            if (Feature->CanReincarnate())
                Add(TEXT("REINCARNATE"));
            Add(TEXT("SETTINGS"));
            Add(TEXT("QUIT"));
            break;
        case EPage::Session:
            Add(TEXT("RESUME"));
            if (bField)
            {
                Add(TEXT("HERD"));
                Add(TEXT("INVITE FRIENDS"));
            }
            else
                Add(TEXT("OPEN THE GATE"));
            if (Feature->CanReincarnate())
                Add(TEXT("REINCARNATE"));
            for (const auto& Extra : Feature->SessionEntries)
                Rows.Add({Extra.Key, EKind::Big, false});
            Add(TEXT("SETTINGS"));
            Add(TEXT("CONTROLS"));
            Add(!bField ? TEXT("LEAVE GAME") : IsHost() ? TEXT("CLOSE THE FIELD") : TEXT("LEAVE THE FIELD"));
            break;
        case EPage::Open:
            Add(TEXT("PLACE"), EKind::Field);
            Add(TEXT("FIELD NAME"), EKind::Field);
            Add(TEXT("ROOM FOR"), EKind::Field);
            Add(TEXT("OPEN THE GATE"), EKind::Act, true);
            Add(TEXT("BACK"), EKind::Act);
            break;
        case EPage::Join:
            Add(TEXT("TYPED"), EKind::Input);
            Add(TEXT("RIDE OVER"), EKind::Act);
            Add(TEXT("BACK"), EKind::Act);
            break;
        case EPage::Riding:
            Add(TEXT("CANCEL"), EKind::Act);
            break;
        case EPage::Failed:
            if (AddressNext)
                Add(TEXT("TYPE AN ADDRESS"), EKind::Act);
            else if (!Retry.IsEmpty())
                Add(TEXT("TRY AGAIN"), EKind::Act);
            Add(TEXT("BACK"), EKind::Act);
            break;
        case EPage::Herd:
            Herd = TrailMenu::Herd(*Player->GetWorld());
            for (int I = 0; I < FMath::Min(Herd.Num(), 8); ++I)
                Rows.Add({TEXT("RIDER"), EKind::Entry, false, I});
            Add(TEXT("INVITE FRIENDS"), EKind::Act, true);
            Add(TEXT("BACK"), EKind::Act);
            break;
        case EPage::Invite:
            InviteText = Feature->InviteText(bInviteCode);
            Add(bInviteCode ? TEXT("COPY CODE") : TEXT("COPY ADDRESS"), EKind::Act);
            Add(TEXT("BACK"), EKind::Act);
            break;
        case EPage::Leave:
            Add(IsHost() ? TEXT("CLOSE THE FIELD") : TEXT("LEAVE"), EKind::Act);
            Add(TEXT("STAY"), EKind::Act);
            break;
        case EPage::SendHome:
            Add(TEXT("SEND HOME"), EKind::Act);
            Add(TEXT("STAY"), EKind::Act);
            break;
        case EPage::Settings:
            Add(TEXT("FPS LIMIT"), EKind::Field);
            Add(TEXT("VSYNC"), EKind::Field);
            Add(TEXT("SHADOWS"), EKind::Field);
            Add(TEXT("REDUCED MOTION"), EKind::Field);
            Add(TEXT("RIDING"), EKind::Field);
            Add(TEXT("STICK DEAD ZONE"), EKind::Field);
            Add(TEXT("STICK LOOK SPEED"), EKind::Field);
            Add(TEXT("INVERT STICK LOOK"), EKind::Field);
            Add(TEXT("CONTROLLER VIBRATION"), EKind::Field);
            Add(TEXT("PADDOCK KEYS"), EKind::Act, true);
            Add(TEXT("BACK"), EKind::Act);
            break;
        case EPage::Controls:
            Add(TEXT("BACK"), EKind::Act);
            break;
        case EPage::PaddockKeys:
            for (int32 I = KeyPage * KeyRows; I < FMath::Min((KeyPage + 1) * KeyRows, PaddockControls::Count); ++I)
                Rows.Add({PaddockControls::Label(PaddockControls::EAction(I)), EKind::Field, false, I});
            Add(KeyPage + 1 < KeyPages ? TEXT("MORE KEYS") : TEXT("FIRST KEYS"), EKind::Act, true);
            Add(TEXT("RESET KEYS"), EKind::Act);
            Add(TEXT("BACK"), EKind::Act);
            break;
        }
        Invalidate(EInvalidateWidgetReason::Paint);
    }
    // The page the menu opened on. Backing out of it resumes riding unless it is the root.
    void SetEntry(EPage P)
    {
        Entry = P;
        Show(P);
    }
    void Back()
    {
        switch (Page)
        {
        case EPage::PaddockKeys:
            bCaptureKey = false;
            Show(EPage::Settings);
            return;
        case EPage::Riding:
            Feature->CancelJoin();
            Show(TrailMenu::Attempt().bHosting ? EPage::Open : EPage::Join);
            return;
        case EPage::Failed:
            Show(TrailMenu::Attempt().bHosting ? EPage::Open : EPage::Join);
            return;
        case EPage::Leave:
            Show(EPage::Session);
            Select(Rows.Last().Id);
            return;
        case EPage::SendHome:
            Show(EPage::Herd);
            return;
        default:
            break;
        }
        if (Page == Root)
        {
            if (!IsTitle())
                Feature->Ride();
        }
        else if (Page == Entry)
            Feature->Ride();
        else
            Show(Root);
    }
    void Change(int32 Delta)
    {
        if (!Rows.IsValidIndex(Selected) || Rows[Selected].Kind != EKind::Field)
            return;
        const FString& Id = Rows[Selected].Id;
        if (Id == TEXT("PLACE"))
            Place = (Place + Delta + TrailMenu::Places().Num()) % TrailMenu::Places().Num();
        else if (Id == TEXT("ROOM FOR"))
            Horses = TrailMenu::MinHorses +
                     (Horses - TrailMenu::MinHorses + Delta + (TrailMenu::MaxHorses - TrailMenu::MinHorses + 1)) %
                         (TrailMenu::MaxHorses - TrailMenu::MinHorses + 1);
        else if (Id == TEXT("RIDING"))
        {
            GConfig->SetBool(TEXT("Riding"), TEXT("Classic"), !FRidingInput::Classic(), GGameUserSettingsIni);
            GConfig->Flush(false, GGameUserSettingsIni);
        }
        else if (Id == TEXT("REDUCED MOTION"))
        {
            GConfig->SetBool(TEXT("Riding"), TEXT("ReducedMotion"), !Riding::ReducedMotion(), GGameUserSettingsIni);
            GConfig->Flush(false, GGameUserSettingsIni);
        }
        else if (Id == TEXT("STICK DEAD ZONE"))
        {
            GConfig->SetFloat(TEXT("Riding"), TEXT("StickDeadZone"),
                FMath::Clamp(FRidingInput::StickDeadZone() + Delta * .05f, .05f, .4f), GGameUserSettingsIni);
            GConfig->Flush(false, GGameUserSettingsIni);
        }
        else if (Id == TEXT("STICK LOOK SPEED"))
        {
            GConfig->SetFloat(TEXT("Riding"), TEXT("StickLookSpeed"),
                FMath::Clamp(FRidingInput::StickLookSpeed() + Delta * .25f, .5f, 2.f), GGameUserSettingsIni);
            GConfig->Flush(false, GGameUserSettingsIni);
        }
        else if (Id == TEXT("INVERT STICK LOOK"))
        {
            GConfig->SetBool(TEXT("Riding"), TEXT("InvertStickLook"), !FRidingInput::InvertStickLook(), GGameUserSettingsIni);
            GConfig->Flush(false, GGameUserSettingsIni);
        }
        else if (Id == TEXT("CONTROLLER VIBRATION"))
        {
            GConfig->SetFloat(TEXT("Feedback"), TEXT("Rumble"),
                FMath::Clamp(GameFeelFeedback::Strength() + Delta * .25f, 0.f, 1.f), GGameUserSettingsIni);
            GConfig->Flush(false, GGameUserSettingsIni);
        }
        else if (auto* Settings = UGameUserSettings::GetGameUserSettings())
        {
            if (Id == TEXT("FPS LIMIT"))
                TrailMenu::ChangeFrameLimit(*Settings, Delta);
            else if (Id == TEXT("VSYNC"))
                Settings->SetVSyncEnabled(!Settings->IsVSyncEnabled());
            else if (Id == TEXT("SHADOWS"))
                Settings->SetShadowQuality((Settings->GetShadowQuality() + Delta + 5) % 5);
            else
                return;
            const IConsoleVariable* Limit = IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS"));
            const bool bKeepOverride = Id != TEXT("FPS LIMIT") && Limit &&
                (Limit->GetFlags() & ECVF_SetByMask) >= ECVF_SetByCommandline;
            const float PreviousLimit = bKeepOverride ? Limit->GetFloat() : 0.f;
            Settings->ApplyNonResolutionSettings();
            if (bKeepOverride)
                GEngine->SetMaxFPS(PreviousLimit);
            Settings->SaveSettings();
        }
        Message.Empty();
    }
    void RideTo(const FString& Wanted)
    {
        FString Out;
        const TrailMenu::ETarget Kind = TrailMenu::ParseTarget(Wanted, Out);
        if (Kind == TrailMenu::ETarget::Invalid)
        {
            Message = TEXT("THAT IS NEITHER A CODE NOR AN ADDRESS. TRY H7K 3QX OR 192.168.1.20:7777");
            if (Page == EPage::Join)
                Select(TEXT("TYPED"));
            return;
        }
        Target = Out;
        // A first-time rider fills in the Rebirth Office before meeting friends.
        Feature->FirstLook(
            [Weak = TWeakPtr<STrailMenu>(SharedThis(this)), Out, bCode = Kind == TrailMenu::ETarget::Code]()
            {
                const TSharedPtr<STrailMenu> Self = Weak.Pin();
                if (!Self || !Self->Feature.IsValid())
                    return;
                TrailMenu::EFailure Failure = TrailMenu::EFailure::None;
                if (Self->Feature->JoinField(Out, bCode, Failure))
                    Self->Show(EPage::Riding);
                else
                    Self->Failed(Failure, FString());
            });
    }
    void Activate()
    {
        if (!Player.IsValid() || !Feature.IsValid() || !Rows.IsValidIndex(Selected))
            return;
        const FRow Row = Rows[Selected];
        const FString& Id = Row.Id;
        if (Page == EPage::PaddockKeys && Row.Kind == EKind::Field)
        {
            bCaptureKey = true;
            bConfirmReset = false;
            Message = TEXT("PRESS A KEY. ESC CANCELS.");
            return;
        }
        if (Id != TEXT("RESET KEYS"))
            bConfirmReset = false;
        if (Id == TEXT("PADDOCK KEYS"))
        {
            KeyPage = 0;
            Show(EPage::PaddockKeys);
            return;
        }
        if (Id == TEXT("MORE KEYS") || Id == TEXT("FIRST KEYS"))
        {
            KeyPage = (KeyPage + 1) % KeyPages;
            Show(EPage::PaddockKeys);
            return;
        }
        if (Id == TEXT("RESET KEYS"))
        {
            if (!bConfirmReset)
            {
                bConfirmReset = true;
                Message = TEXT("PRESS RESET KEYS AGAIN TO RESTORE DEFAULTS.");
            }
            else
            {
                PaddockControls::Reset();
                bConfirmReset = false;
                Message = TEXT("DEFAULT KEYS RESTORED.");
            }
            return;
        }
        if (Row.Kind == EKind::Field)
        {
            if (Id == TEXT("FIELD NAME"))
                Selected++;
            else
                Change(1);
            return;
        }
        if (Page == EPage::Session)
            if (const auto* Extra = Feature->SessionEntries.FindByPredicate([&](const auto& E) { return E.Key == Id; }))
            {
                const TFunction<void()> Run = Extra->Value;
                const TWeakObjectPtr<UTrailMenuFeature> Owner = Feature;
                Owner->Ride(); // May destroy this widget; use only locals afterwards.
                // Ride() keeps the menu while there is no horse to ride; run nothing over it.
                if (Run && Owner.IsValid() && !Owner->IsMenuOpen())
                    Run();
                return;
            }
        if (Id == TEXT("RIDE ALONE"))
            Feature->FirstLook(
                [Owner = Feature]()
                {
                    if (Owner.IsValid())
                        Owner->Ride();
                });
        else if (Id == TEXT("RESUME"))
            Feature->Ride();
        else if (Id == TEXT("OPEN A FIELD") || (Id == TEXT("OPEN THE GATE") && Page != EPage::Open))
        {
            Show(EPage::Open);
            Select(TEXT("OPEN THE GATE"));
        }
        else if (Id == TEXT("OPEN THE GATE"))
        {
            FieldName = TrailMenu::CleanFieldName(FieldName);
            if (FieldName.IsEmpty())
            {
                Message = TEXT("EVERY FIELD NEEDS A NAME. THE OFFICE INSISTS.");
                Select(TEXT("FIELD NAME"));
                return;
            }
            Feature->FirstLook(
                [Weak = TWeakPtr<STrailMenu>(SharedThis(this))]()
                {
                    if (const TSharedPtr<STrailMenu> Self = Weak.Pin(); Self && Self->Feature.IsValid())
                    {
                        Self->Target.Empty();
                        Self->Feature->OpenField(Self->Place, Self->Horses, Self->FieldName);
                        Self->Show(EPage::Riding);
                    }
                });
        }
        else if (Id == TEXT("JOIN FRIENDS"))
            Show(EPage::Join);
        else if (Id == TEXT("HERD"))
            Show(EPage::Herd);
        else if (Id == TEXT("INVITE FRIENDS"))
            Show(EPage::Invite);
        else if (Id == TEXT("REINCARNATE"))
            Feature->Reincarnate(IsTitle());
        else if (Id == TEXT("SETTINGS"))
            Show(EPage::Settings);
        else if (Id == TEXT("CONTROLS"))
            Show(EPage::Controls);
        else if (Id == TEXT("QUIT"))
            UKismetSystemLibrary::QuitGame(Player.Get(), Player.Get(), EQuitPreference::Quit, false);
        else if (Id == TEXT("LEAVE GAME"))
            UGameplayStatics::OpenLevel(Player.Get(), FName(TrailMenu::TitleMap()));
        else if (Id == TEXT("LEAVE THE FIELD") || (Id == TEXT("CLOSE THE FIELD") && Page == EPage::Session))
        {
            Show(EPage::Leave);
            Selected = 1;
        }
        else if (Id == TEXT("LEAVE") || Id == TEXT("CLOSE THE FIELD"))
        {
            if (TrailMenu::bReviewGuest)
                return;
            Feature->LeaveField();
        }
        else if (Id == TEXT("TYPED") || Id == TEXT("RIDE OVER"))
            RideTo(Typed);
        else if (Id == TEXT("TRY AGAIN"))
        {
            if (Retry == TEXT("OPEN"))
            {
                Feature->OpenField(Place, Horses, FieldName);
                Show(EPage::Riding);
            }
            else
                RideTo(Target);
        }
        else if (Id == TEXT("TYPE AN ADDRESS"))
        {
            Typed.Empty();
            Show(EPage::Join);
        }
        else if (Id == TEXT("RIDER"))
        {
            if (Herd.IsValidIndex(Row.Rider) && IsHost() && !Herd[Row.Rider].bYou && Herd[Row.Rider].State.IsValid())
            {
                Kick = Herd[Row.Rider];
                Show(EPage::SendHome);
                Selected = 1;
            }
        }
        else if (Id == TEXT("SEND HOME"))
        {
            Feature->SendHome(Kick.State.Get());
            Show(EPage::Herd);
        }
        else if (Id == TEXT("STAY"))
            Back();
        else if (Id == TEXT("COPY CODE") || Id == TEXT("COPY ADDRESS"))
        {
            FPlatformApplicationMisc::ClipboardCopy(*InviteText);
            Message = TEXT("COPIED. PASTE IT WHEREVER YOUR FRIENDS ARE.");
        }
        else if (Id == TEXT("BACK"))
        {
            if (Page == EPage::Join || Page == EPage::Failed)
                Show(EPage::Title);
            else
                Back();
        }
        else if (Id == TEXT("CANCEL"))
            Back();
    }
    void OnChar(TCHAR C)
    {
        if (!Rows.IsValidIndex(Selected))
            return;
        const FString& Id = Rows[Selected].Id;
        if (Id == TEXT("TYPED") && Typed.Len() < TrailMenu::MaxTyped &&
            (FChar::IsAlnum(C) || C == '.' || C == ':' || C == ' ' || C == '-'))
        {
            Message.Empty();
            Typed.AppendChar(FChar::ToUpper(C));
        }
        if (Id == TEXT("FIELD NAME") && FieldName.Len() < TrailMenu::MaxFieldName && TrailMenu::IsFieldNameChar(C) &&
            !(C == ' ' && (FieldName.IsEmpty() || FieldName.EndsWith(TEXT(" ")))))
        {
            Message.Empty();
            FieldName.AppendChar(FChar::ToUpper(C));
        }
    }
    FReply OnKeyDown(const FGeometry&, const FKeyEvent& Event) override
    {
        const auto Key = Event.GetKey();
        if (bCaptureKey)
        {
            if (Event.IsRepeat())
                return FReply::Handled();
            if (Key == EKeys::Escape || Key == EKeys::Gamepad_FaceButton_Right || Key == EKeys::Gamepad_Special_Right)
            {
                bCaptureKey = false;
                Message = TEXT("KEY CHANGE CANCELLED.");
            }
            else if (Event.IsControlDown() || Event.IsAltDown() || Event.IsShiftDown() || Event.IsCommandDown())
                Message = TEXT("USE ONE KEY WITHOUT A MODIFIER.");
            else if (Rows.IsValidIndex(Selected))
            {
                const auto Result = PaddockControls::Set(PaddockControls::EAction(Rows[Selected].Rider), Key);
                if (Result == PaddockControls::EBindResult::Saved)
                {
                    bCaptureKey = false;
                    Message = TEXT("KEY SAVED.");
                }
                else
                    Message = Result == PaddockControls::EBindResult::InUse ? TEXT("THAT KEY IS IN USE. PICK ANOTHER.")
                                                                            : TEXT("THAT KEY IS RESERVED. PICK ANOTHER.");
            }
            return FReply::Handled();
        }
        const FString Id = Rows.IsValidIndex(Selected) ? Rows[Selected].Id : FString();
        FString* Text = Id == TEXT("TYPED") ? &Typed : Id == TEXT("FIELD NAME") ? &FieldName : nullptr;
        if (Key == EKeys::Escape || Key == EKeys::Gamepad_FaceButton_Right || Key == EKeys::Gamepad_Special_Right)
            Back();
        else if (Key == EKeys::Up || Key == EKeys::Down || Key == EKeys::Gamepad_DPad_Up || Key == EKeys::Gamepad_DPad_Down ||
                 Key == EKeys::Gamepad_LeftStick_Up || Key == EKeys::Gamepad_LeftStick_Down)
        {
            bConfirmReset = false;
            if (Rows.Num())
                Selected = (Selected + (Key == EKeys::Down || Key == EKeys::Gamepad_DPad_Down || Key == EKeys::Gamepad_LeftStick_Down ? 1 : Rows.Num() - 1)) % Rows.Num();
        }
        else if (Key == EKeys::Left || Key == EKeys::Right || Key == EKeys::Gamepad_DPad_Left || Key == EKeys::Gamepad_DPad_Right ||
                 Key == EKeys::Gamepad_LeftStick_Left || Key == EKeys::Gamepad_LeftStick_Right)
            Change(Key == EKeys::Right || Key == EKeys::Gamepad_DPad_Right || Key == EKeys::Gamepad_LeftStick_Right ? 1 : -1);
        else if ((Key == EKeys::Enter || Key == EKeys::Gamepad_FaceButton_Bottom) && !Event.IsRepeat())
            Activate();
        else if (Key == EKeys::Tab && Feature.IsValid() && Feature->InField())
        {
            if (Page == EPage::Herd)
                Feature->Ride();
            else
                Show(EPage::Herd);
        }
        else if (Key == EKeys::R && Page == EPage::Title && !Text && TrailMenu::CanRideBack(TrailMenu::LastExit()))
            RideTo(TrailMenu::LastExit().Target);
        else if (Text)
        {
            if (Key == EKeys::BackSpace && !Text->IsEmpty())
            {
                Text->LeftChopInline(1);
                Message.Empty();
            }
            if (Key == EKeys::Delete && !Text->IsEmpty())
            {
                Text->Empty();
                Message.Empty();
            }
            if (Key == EKeys::V && Event.IsControlDown())
            {
                const FString Previous = *Text;
                const FString PreviousMessage = Message;
                FString Paste;
                FPlatformApplicationMisc::ClipboardPaste(Paste);
                Text->Empty();
                Type(Paste.TrimStartAndEnd());
                if (*Text != Previous)
                    Message.Empty();
                else
                    Message = PreviousMessage;
            }
        }
        return FReply::Handled();
    }
    FReply OnKeyChar(const FGeometry&, const FCharacterEvent& Event) override
    {
        OnChar(Event.GetCharacter());
        return FReply::Handled();
    }
    void Tick(const FGeometry& G, const double Now, const float Delta) override
    {
        SLeafWidget::Tick(G, Now, Delta);
        if (!Feature.IsValid())
            return;
        auto& A = TrailMenu::Attempt();
        if (Page == EPage::Riding)
        {
            if (A.Failure != TrailMenu::EFailure::None)
                // Keep the failure: a failed join usually reloads the title, which shows it again.
                Failed(A.Failure, A.Status);
            else if (FFieldRides::Get().HasFailed())
                Feature->Fail(A.bHosting ? TrailMenu::EFailure::OpenFailed : TrailMenu::EFailure::Refused,
                              FFieldRides::Get().StatusNow());
            else if (A.bActive && !A.bHosting && FPlatformTime::Seconds() - Feature->JoinStarted > TrailMenu::JoinTimeout)
            {
                Feature->CancelJoin();
                Feature->Fail(TrailMenu::EFailure::NobodyCame);
            }
        }
        if (Page == EPage::Herd && FMath::Fmod(Now, .5) < Delta)
        {
            // Riders come and go while the page is open.
            const int32 Was = Selected;
            Herd = TrailMenu::Herd(*Player->GetWorld());
            const int32 Riders = Rows.FilterByPredicate([](const FRow& R) { return R.Kind == EKind::Entry; }).Num();
            if (Riders != FMath::Min(Herd.Num(), 8))
            {
                Show(EPage::Herd);
                Selected = FMath::Min(Was, Rows.Num() - 1);
            }
        }
        if (Page == EPage::SendHome && !Kick.State.IsValid())
            Show(EPage::Herd);
    }
    float Scale(const FGeometry& G) const
    {
        return FMath::Min(G.GetLocalSize().X / 1250.f, G.GetLocalSize().Y / 900.f);
    }
    float Top() const
    {
        switch (Page)
        {
        case EPage::Title:
            return Rows.Num() > 5 ? 290 : 345;
        case EPage::Open:
            return 232;
        case EPage::Session:
            return Feature.IsValid() && Feature->InField() ? 250 : 232;
        case EPage::Herd:
        case EPage::Join:
        case EPage::Settings:
            return 250;
        case EPage::PaddockKeys:
            return 230;
        case EPage::Riding:
            return 560;
        case EPage::Failed:
        case EPage::Leave:
            return 420;
        case EPage::SendHome:
            return 400;
        case EPage::Invite:
            return 470;
        case EPage::Controls:
            return 705;
        }
        return 314;
    }
    bool Compact() const
    {
        return Page == EPage::Session && Rows.Num() > 5;
    }
    TArray<FSlot> Slots() const
    {
        TArray<FSlot> Out;
        float Y = Top();
        for (const FRow& R : Rows)
        {
            if (R.bGap)
                Y += 22;
            switch (R.Kind)
            {
            case EKind::Big:
                Out.Add({Y, Compact() ? 62.f : 76.f, 425});
                Y += Compact() ? 70 : Page == EPage::Title && Rows.Num() > 5 ? 82 : 88;
                break;
            case EKind::Field:
                Out.Add({Y, 46, 700});
                Y += 52;
                break;
            case EKind::Input:
                Out.Add({Y, 70, 560});
                Y += 82;
                break;
            case EKind::Act:
                Out.Add({Y, 56, 440});
                Y += 62;
                break;
            case EKind::Entry:
                Out.Add({Y, 58, 660});
                Y += 64;
                break;
            }
        }
        return Out;
    }
    int Hit(const FGeometry& G, const FPointerEvent& E) const
    {
        const auto P = G.AbsoluteToLocal(E.GetScreenSpacePosition()) / Scale(G);
        const TArray<FSlot> S = Slots();
        for (int I = 0; I < S.Num(); ++I)
            if (P.X >= 48 && P.X < 48 + S[I].W && P.Y >= S[I].Y && P.Y < S[I].Y + S[I].H)
                return I;
        return INDEX_NONE;
    }
    FReply OnMouseMove(const FGeometry& G, const FPointerEvent& E) override
    {
        if (bCaptureKey)
            return FReply::Handled();
        int I = Hit(G, E);
        if (I != INDEX_NONE && !E.GetCursorDelta().IsNearlyZero())
        {
            if (I != Selected)
                bConfirmReset = false;
            Selected = I;
        }
        return FReply::Handled();
    }
    FReply OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E) override
    {
        if (bCaptureKey)
            return FReply::Handled();
        int I = Hit(G, E);
        if (I != INDEX_NONE && E.GetEffectingButton() == EKeys::LeftMouseButton)
        {
            Selected = I;
            if (Rows[I].Kind != EKind::Input && Rows[I].Id != TEXT("FIELD NAME"))
                Activate();
        }
        return FReply::Handled();
    }
    int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
                  const FWidgetStyle&, bool) const override;

  private:
    bool IsHost() const
    {
        return Feature.IsValid() && Feature->IsHost() && !TrailMenu::bReviewGuest;
    }
    FString RowText(const FRow& R) const;
    TWeakObjectPtr<UTrailMenuFeature> Feature;
    TWeakObjectPtr<APlayerController> Player;
    TSharedPtr<FStandaloneCompositeFont> Font;
    TArray<FRow> Rows;
    TArray<TrailMenu::FRider> Herd;
    TrailMenu::FRider Kick;
    TrailMenu::FCopy FailCopy;
    EPage Root = EPage::Title, Page = EPage::Title, Entry = EPage::Title;
    int Selected = 0;
    int32 Place = 0, Horses = TrailMenu::MaxHorses;
    static constexpr int32 KeyRows = 5; // the page also holds three buttons
    static constexpr int32 KeyPages = (PaddockControls::Count + KeyRows - 1) / KeyRows;
    int32 KeyPage = 0;
    bool bInviteCode = false, AddressNext = false, bCaptureKey = false, bConfirmReset = false;
    FString Typed, Message, FieldName, Target, Retry, InviteText;
};

FString STrailMenu::RowText(const FRow& R) const
{
    if (Page == EPage::PaddockKeys && R.Kind == EKind::Field)
        return PaddockControls::Display(PaddockControls::EAction(R.Rider));
    if (R.Id == TEXT("PLACE"))
        return TrailMenu::Places()[Place].Name;
    if (R.Id == TEXT("ROOM FOR"))
        return FString::Printf(TEXT("%d HORSES"), Horses);
    if (R.Id == TEXT("FIELD NAME"))
        return FieldName;
    if (R.Id == TEXT("RIDING"))
        return FRidingInput::Classic() ? TEXT("CLASSIC") : TEXT("MOUSE");
    if (R.Id == TEXT("REDUCED MOTION"))
        return Riding::ReducedMotion() ? TEXT("ON") : TEXT("OFF");
    if (R.Id == TEXT("STICK DEAD ZONE"))
        return FString::Printf(TEXT("%.0f%%"), FRidingInput::StickDeadZone() * 100.f);
    if (R.Id == TEXT("STICK LOOK SPEED"))
        return FString::Printf(TEXT("%.0f%%"), FRidingInput::StickLookSpeed() * 100.f);
    if (R.Id == TEXT("INVERT STICK LOOK"))
        return FRidingInput::InvertStickLook() ? TEXT("ON") : TEXT("OFF");
    if (R.Id == TEXT("CONTROLLER VIBRATION"))
        return FString::Printf(TEXT("%.0f%%"), GameFeelFeedback::Strength() * 100.f);
    if (auto* Settings = UGameUserSettings::GetGameUserSettings())
    {
        if (R.Id == TEXT("FPS LIMIT"))
        {
            const int32 Limit = FMath::RoundToInt(Settings->GetFrameRateLimit());
            return Limit > 0 ? FString::Printf(TEXT("%d FPS"), Limit) : FString(TEXT("UNLIMITED"));
        }
        if (R.Id == TEXT("VSYNC"))
            return Settings->IsVSyncEnabled() ? TEXT("ON") : TEXT("OFF");
        if (R.Id == TEXT("SHADOWS"))
        {
            const TCHAR* Levels[] = {TEXT("LOW"), TEXT("MEDIUM"), TEXT("HIGH"), TEXT("EPIC"), TEXT("CINEMATIC")};
            return Levels[FMath::Clamp(Settings->GetShadowQuality(), 0, 4)];
        }
    }
    return R.Id;
}

int32 STrailMenu::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out,
                          int32 Layer, const FWidgetStyle&, bool) const
{
    using namespace TrailMenu;
    if (!Player.IsValid() || !Feature.IsValid())
        return Layer;
    const float S = Scale(G);
    if (S <= 0)
        return Layer;
    const double Now = FPlatformTime::Seconds();
    const bool bBlink = FMath::Fmod(Now, 1.0) < .6;
    auto Geo = [&](float X, float Y, float W, float H)
    { return G.ToPaintGeometry(FVector2f(W * S, H * S), FSlateLayoutTransform(FVector2f(X * S, Y * S))); };
    const FLinearColor Dark(.001f, .005f, .004f, .86f);
    FSlateDrawElement::MakeGradient(Out, Layer, Geo(0, 0, 840, G.GetLocalSize().Y / S),
                                    {FSlateGradientStop(FVector2f::ZeroVector, Dark),
                                     FSlateGradientStop(FVector2f(315 * S, 0), FLinearColor(.002f, .006f, .005f, .64f)),
                                     FSlateGradientStop(FVector2f(840 * S, 0), FLinearColor::Transparent)},
                                    Orient_Vertical);
    auto Box = [&](float X, float Y, float W, float H, FLinearColor Color, int32 Above = 1)
    {
        FSlateDrawElement::MakeBox(Out, Layer + Above, Geo(X, Y, W, H), FCoreStyle::Get().GetBrush("WhiteBrush"),
                                   ESlateDrawEffect::None, Color);
    };
    auto Outline = [&](float X, float Y, float W, float H, float T, FLinearColor Color)
    {
        Box(X, Y, W, T, Color, 2);
        Box(X, Y + H - T, W, T, Color, 2);
        Box(X, Y, T, H, Color, 2);
        Box(X + W - T, Y, T, H, Color, 2);
    };
    auto Label = [&](float X, float Y, float Size, const FString& Value, FLinearColor Color = FLinearColor::White)
    {
        FSlateDrawElement::MakeText(Out, Layer + 2, Geo(X, Y, 1400, 170), Value, FSlateFontInfo(Font, Size * S),
                                    ESlateDrawEffect::None, Color);
    };
    const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
    auto Width = [&](float Size, const FString& Value)
    { return Measure->Measure(Value, FSlateFontInfo(Font, Size)).X; };
    // Text sits a little above the middle of its bar, as the title rows always have.
    auto Centre = [](float H, float Size) { return (H - 1.85f * Size) / 2; };
    auto Keys = [&](const FString& Text) { Label(55, 816, 20, Text); };
    // A paragraph that wraps before it leaves the dark wash. Returns the next free line.
    auto Para = [&](float Y, float Size, const FString& Text, FLinearColor Color = FLinearColor::White, bool bBacked = false)
    {
        TArray<FString> Words;
        Text.ParseIntoArray(Words, TEXT(" "));
        FString Line;
        const auto DrawLine = [&]()
        {
            if (bBacked)
                Box(48, Y, FMath::Min(740.f, Width(Size, Line) + 24.f), Size * 1.8f, Panel);
            Label(57, Y, Size, Line, Color);
            Y += Size * 1.8f;
        };
        for (const FString& Word : Words)
        {
            const FString Next = Line.IsEmpty() ? Word : Line + TEXT(" ") + Word;
            if (!Line.IsEmpty() && Width(Size, Next) > 720)
            {
                DrawLine();
                Line = Word;
            }
            else
                Line = Next;
        }
        if (!Line.IsEmpty())
            DrawLine();
        return Y;
    };
    auto Heading = [&](const FString& Text, const FString& Sub = FString())
    {
        // Pages over a running field carry the herd count. Pages over the title do not.
        if (Root == EPage::Title)
        {
            Label(54, 60, 53, Text);
            if (!Sub.IsEmpty())
                Label(57, 140, 20, Sub, Dim);
            return;
        }
        auto* State = Player->GetWorld()->GetGameState();
        Box(57, 84, 15, 15, Lime);
        Label(87, 67, 23,
              !Feature->InField() ? FString(TEXT("SOLO"))
                                  : FString::Printf(TEXT("%d IN THE FIELD"), State ? State->PlayerArray.Num() : 1));
        Label(54, 105, 53, Text);
        if (!Sub.IsEmpty())
            Label(57, 192, 19, Sub, Dim);
    };

    const FString Field = Feature->FieldName();
    switch (Page)
    {
    case EPage::Title:
    {
        Label(51, 57, 50, TEXT("REINCARNATED"));
        Label(47, 121, 101, TEXT("AS A HORSE"));
        const FExit& Exit = LastExit();
        const FString Why = ExitLine(Exit);
        if (!Why.IsEmpty())
        {
            const float Y = CanRideBack(Exit) ? 790 : 812;
            Box(57, Y + 15, 9, 9, Lime);
            Label(76, Y, 21, Why);
        }
        if (CanRideBack(Exit))
        {
            const FString Line = RideBackLine(Exit) + TEXT("     ");
            const float W = Width(19, Line) + Width(19, TEXT("[R]  RIDE BACK"));
            Box(48, 832, W + 46, 44, Panel);
            Label(70, 837, 19, Line, Dim);
            Label(70 + Width(19, Line), 837, 19, TEXT("[R]  RIDE BACK"), Lime);
        }
        break;
    }
    case EPage::Session:
        Heading(Feature->InField() ? Field
                                   : Player->GetWorld()->GetMapName() == TEXT("PineTrail") ? FString(TEXT("PINE VALLEY"))
                                                                                         : FString(TEXT("ARENA")),
                !Feature->InField() ? FString()
                                    : FString(TEXT("THE FIELD KEEPS GOING WHILE YOU ARE IN HERE.")));
        Keys(TEXT("[ ESC ]    RESUME"));
        break;
    case EPage::Open:
    {
        Box(57, 52, 15, 15, Lime);
        Label(87, 35, 21, TEXT("FORM H-2     FIELD PERMIT"));
        Label(54, 66, 58, TEXT("OPEN A FIELD"));
        Label(57, 160, 17, TEXT("FRIENDS NEED SOMEWHERE TO STAND. THE OFFICE NEEDS A FORM."), Dim);
        Box(57, 771, 9, 9, Lime);
        Label(76, 761, 15, TEXT("CLERK"), Dim);
        Label(136, 757, 19, Message.IsEmpty() ? Quip(Selected, Horses, FFieldRides::Get().Online(), FFieldRides::Get().Registered()) : Message, Lime);
        Label(55, 826, 15, TEXT("[UP / DOWN]  CHOOSE     [LEFT / RIGHT]  CHANGE     [ENTER]  OPEN     [ESC]  BACK"),
              Dim);
        break;
    }
    case EPage::Join:
        Heading(TEXT("JOIN FRIENDS"), FFieldRides::Get().Online()
                                          ? TEXT("GATE CODE OR ADDRESS      ASK THE HOST. A CODE LOOKS LIKE H7K 3QX")
                                          : TEXT("SERVER ADDRESS      ASK THE HOST. IT LOOKS LIKE 192.168.1.20:7777"));
        Para(480, 21, Message, Lime, true);
        Keys(TEXT("[ ENTER ]    RIDE OVER        [ CTRL V ]    PASTE        [ ESC ]    BACK"));
        break;
    case EPage::Riding:
    {
        const bool bHosting = Attempt().bHosting;
        Heading(bHosting ? TEXT("OPENING THE GATE") : TEXT("RIDING OVER"), bHosting ? FieldName : FormatCode(Target));
        const int32 Step = bHosting ? 0 : Feature->JoinStep();
        const TCHAR* Steps[] = {bHosting ? TEXT("STAMPING THE PERMIT") : TEXT("KNOCKING ON THE GATE"),
                                bHosting ? TEXT("UNLATCHING THE GATE") : TEXT("CHECKING YOUR PAPERWORK"),
                                bHosting ? TEXT("WALKING IN") : TEXT("WALKING IN")};
        for (int I = 0; I < 3; ++I)
        {
            const float Y = 250 + I * 70;
            const FLinearColor Ink = I < Step ? Lime : I == Step ? FLinearColor::White : FLinearColor(1, 1, 1, .32f);
            if (I < Step)
                Box(59, Y + 20, 16, 16, Lime);
            else if (I == Step)
                Box(59, Y + 20, 16, 16, bBlink ? FLinearColor::White : FLinearColor(1, 1, 1, .5f));
            else
                Outline(59, Y + 20, 16, 16, 2, Ink);
            Label(95, Y, 30, FString(Steps[I]) + (I == Step ? TEXT("...") : TEXT("")), Ink);
        }
        const FString Status = FFieldRides::Get().StatusNow();
        if (!Status.IsEmpty())
            Label(57, 480, 19, Status, Dim);
        Keys(TEXT("[ ESC ]    CANCEL"));
        break;
    }
    case EPage::Failed:
        Heading(FailCopy.Heading);
        Para(Para(170, 24, FailCopy.Line), 22, FailCopy.Detail, Dim);
        Keys(TEXT("[ ESC ]    BACK"));
        break;
    case EPage::Herd:
        Heading(TEXT("THE HERD"), IsHost() ? TEXT("THE FIELD KEEPS GOING. PICK A HORSE AND PRESS ENTER TO SEND IT HOME.")
                                           : TEXT("THE FIELD KEEPS GOING. EVERYONE HERE, AND HOW FAR AWAY THEY ARE."));
        Keys(TEXT("[ TAB ]    CLOSE        [ ESC ]    BACK"));
        break;
    case EPage::Invite:
    {
        Heading(TEXT("INVITE FRIENDS"));
        // The code is the whole invite. A long address shrinks to stay clear of the horse.
        const float Size = bInviteCode ? 112 : FMath::Min(80.f, 80.f * 560 / FMath::Max(1.f, Width(80, InviteText)));
        Label(52, bInviteCode ? 196 : 206, Size, bInviteCode ? FormatCode(InviteText) : InviteText, Lime);
        Para(Para(360, 21,
                  bInviteCode ? TEXT("FRIENDS PICK JOIN FRIENDS AND TYPE THIS IN.")
                              : TEXT("FRIENDS ON YOUR NETWORK PICK JOIN FRIENDS AND TYPE THIS IN.")),
             21,
             bInviteCode ? TEXT("SPACES AND DASHES DO NOT MATTER. NEITHER DOES SHOUTING.")
                         : TEXT("FROM FURTHER AWAY THEY NEED A FORWARDED PORT OR A VPN."),
             Dim);
        if (IsHost())
        {
            const int32 Friends = FMath::Max(0, TrailMenu::Herd(*Player->GetWorld()).Num() - 1);
            Box(57, 712, 9, 9, Lime);
            Label(76, 698, 21,
                  Friends == 0   ? FString(TEXT("WAITING FOR FRIENDS"))
                  : Friends == 1 ? FString(TEXT("1 FRIEND JOINED"))
                                 : FString::Printf(TEXT("%d FRIENDS JOINED"), Friends));
        }
        Label(57, 740, 21, Message, Lime);
        Keys(TEXT("[ ESC ]    BACK"));
        break;
    }
    case EPage::Leave:
    {
        const int32 Others = FMath::Max(0, TrailMenu::Herd(*Player->GetWorld()).Num() - 1);
        Heading(IsHost() ? TEXT("CLOSE YOUR FIELD?") : TEXT("LEAVE THE FIELD?"));
        Label(57, 200, 24,
              !IsHost()    ? FString(TEXT("YOUR HORSE TROTS OFF THROUGH THE GATE."))
              : Others > 0 ? FString::Printf(TEXT("%d %s WILL BE SENT HOME."), Others, Others > 1 ? TEXT("HORSES") : TEXT("HORSE"))
                           : FString(TEXT("NOBODY ELSE IS HERE.")));
        Label(57, 246, 24, IsHost() ? TEXT("THE FIELD GOES WITH YOU.") : TEXT("THE OTHERS KEEP RIDING."), Dim);
        Keys(TEXT("[ ESC ]    STAY"));
        break;
    }
    case EPage::SendHome:
        Heading(FString::Printf(TEXT("SEND %s HOME?"), *Kick.Name));
        Label(57, 200, 24, TEXT("THEY CAN RIDE BACK LATER."));
        Label(57, 246, 24, TEXT("A NUDGE, NOT A BAN. THE OFFICE WILL NOT ASK WHY."), Dim);
        Keys(TEXT("[ ESC ]    STAY"));
        break;
    case EPage::Settings:
        Heading(TEXT("SETTINGS"));
        Keys(TEXT("[ LEFT / RIGHT OR D-PAD ]    CHANGE        [ ESC / RIGHT BUTTON ]    BACK"));
        break;
    case EPage::PaddockKeys:
        Heading(TEXT("PADDOCK KEYS"), Message.IsEmpty() ? FString::Printf(TEXT("KEYBOARD  ·  PAGE %d OF %d"), KeyPage + 1, KeyPages) : Message);
        Keys(TEXT("[ ENTER / BOTTOM BUTTON ]    CHANGE        [ ESC / RIGHT BUTTON ]    BACK"));
        break;
    case EPage::Controls:
    {
        Heading(TEXT("CONTROLS"));
        TArray<const TCHAR*> Lines;
        if (FRidingInput::Classic())
            Lines.Append({TEXT("W    MOVE FORWARD"), TEXT("A / D    STEER"), TEXT("S    BRAKE"),
                          TEXT("1 / 2    WALK / TROT"), TEXT("3 / 4    CANTER / GALLOP"), TEXT("SPACE    JUMP")});
        else
            Lines.Append({TEXT("MOUSE    LOOK AND TURN"), TEXT("W / S    FORWARD / BACK     A / D    STRAFE"),
                          TEXT("SHIFT    GALLOP     CTRL    WALK"), TEXT("1 - 4    GAIT     SPACE    JUMP"),
                          TEXT("ALT    FREE LOOK     WHEEL    ZOOM"), TEXT("F5    CHANGE VIEW")});
        if (Feature->InField())
            Lines.Append({TEXT("TAB    HERD"), TEXT("I    INVITE")});
        const float Step = Lines.Num() > 6 ? 54 : 63;
        for (int I = 0; I < Lines.Num(); ++I)
            Label(57, 245 + I * Step, 26, Lines[I], I >= 6 ? Lime : FLinearColor::White);
        const float PanelX = FMath::Max(740.f, G.GetLocalSize().X / S - 490.f);
        Box(PanelX, 225, 470, 400, FLinearColor(.001f, .005f, .004f, .8f));
        Label(PanelX + 20, 245, 24, TEXT("CONTROLLER"), Lime);
        Label(PanelX + 20, 300, 21, TEXT("LEFT STICK    MOVE"));
        Label(PanelX + 20, 345, 21, TEXT("RIGHT STICK    LOOK"));
        Label(PanelX + 20, 390, 21, TEXT("D-PAD UP / DOWN    GAIT"));
        Label(PanelX + 20, 435, 21, TEXT("BOTTOM BUTTON    JUMP"));
        Label(PanelX + 20, 480, 21, TEXT("RIGHT STICK CLICK    VIEW"));
        Label(PanelX + 20, 525, 21, TEXT("MENU BUTTON    MENU"));
        Label(PanelX + 20, 570, 21, TEXT("LEFT STICK CLICK    PADDOCK GUIDE"));
        Keys(TEXT("[ ESC / RIGHT BUTTON ]    BACK"));
        break;
    }
    }

    const TArray<FSlot> Placed = Slots();
    for (int I = 0; I < Rows.Num(); ++I)
    {
        const FRow& R = Rows[I];
        const FSlot& At = Placed[I];
        const bool bOn = I == Selected;
        const FLinearColor Ink = bOn ? FLinearColor::Black : FLinearColor::White;
        // Herd rows reach past the wash into bright scenery, so each sits on a dark plate in the bar's shape.
        if (!bOn && R.Kind == EKind::Entry)
        {
            const FLinearColor Plate(.001f, .005f, .004f, .72f);
            Box(48, At.Y, At.W - 25, At.H, Plate);
            for (int J = 0; J < 25; ++J)
                Box(48 + At.W - 25 + J, At.Y, 1, At.H * (1 - .34f * (J + 1) / 25), Plate);
        }
        if (bOn)
        {
            // The lime bar with its cut corner: the right edge drops to two thirds, then cuts back 25.
            Box(48, At.Y, At.W - 25, At.H, Lime);
            for (int J = 0; J < 25; ++J)
                Box(48 + At.W - 25 + J, At.Y, 1, At.H * (1 - .34f * (J + 1) / 25), Lime);
            if (R.Kind == EKind::Big)
                for (int J = 0; J < 24; ++J)
                    Box(48 + At.W - 65 + J, At.Y + At.H * .29f + J * .66f, 1, At.H * .42f - J * 1.32f,
                        FLinearColor::Black);
        }
        switch (R.Kind)
        {
        case EKind::Big:
        {
            const float Size = Compact() ? 28 : 32;
            Label(75, At.Y + Centre(At.H, Size), Size, R.Id, Ink);
            break;
        }
        case EKind::Act:
            Label(75, At.Y + Centre(At.H, 27), 27, R.Id, Ink);
            break;
        case EKind::Input:
        {
            const FString Placeholder = FFieldRides::Get().Online() ? TEXT("H7K 3QX") : TEXT("192.168.1.20:7777");
            const bool bEmpty = Typed.IsEmpty();
            Label(75, At.Y + Centre(At.H, 36), 36, bEmpty ? Placeholder : Typed,
                  bEmpty ? FLinearColor(Ink.R, Ink.G, Ink.B, .4f) : Ink);
            if (bOn && bBlink)
                Box(77 + (bEmpty ? 0 : Width(36, Typed)), At.Y + 14, 3, At.H - 28, Ink);
            break;
        }
        case EKind::Field:
        {
            Label(75, At.Y + Centre(At.H, 17), 17, R.Id, bOn ? FLinearColor::Black : Dim);
            const bool bName = R.Id == TEXT("FIELD NAME");
            FString Value = RowText(R);
            if (bOn && !bName && Page != EPage::PaddockKeys)
                Value = FString(TEXT("<  ")) + Value + TEXT("  >");
            Label(285, At.Y + Centre(At.H, 23), 23, Value, Ink);
            if (bName && bOn && bBlink)
                Box(287 + Width(23, Value), At.Y + 11, 3, At.H - 22, Ink);
            break;
        }
        case EKind::Entry:
        {
            if (!Herd.IsValidIndex(R.Rider))
                break;
            const FRider& Who = Herd[R.Rider];
            const FLinearColor Edge = bOn ? FLinearColor::Black : FLinearColor(1, 1, 1, .85f);
            Box(75, At.Y + 16, 26, 26, Edge);
            Box(78, At.Y + 19, 20, 20, FLinearColor(Who.Coat.R, Who.Coat.G, Who.Coat.B, 1), 2);
            Label(119, At.Y + Centre(At.H, 28), 28, Who.Name, Ink);
            float X = 119 + Width(28, Who.Name) + 16;
            auto DrawTag = [&](const FString& Text)
            {
                const float W = Width(16, Text) + 20;
                Outline(X, At.Y + 16, W, 27, 2, bOn ? FLinearColor::Black : FLinearColor(1, 1, 1, .85f));
                Label(X + 10, At.Y + 16 + Centre(27, 16), 16, Text, Ink);
                X += W + 10;
            };
            if (Who.bYou)
                DrawTag(TEXT("YOU"));
            if (Who.bHost)
                DrawTag(TEXT("HOST"));
            if (bOn && IsHost() && !Who.bYou)
            {
                const FString Pill = TEXT("[ENTER]  SEND HOME");
                const float W = Width(16, Pill) + 20;
                Box(X, At.Y + 16, W, 27, FLinearColor::Black, 2);
                Label(X + 10, At.Y + 16 + Centre(27, 16), 16, Pill, Lime);
            }
            FString Meta = Who.Title;
            if (!(Who.bHost && Who.bYou) && !(Who.bHost && Player->GetNetMode() == NM_ListenServer))
                Meta += (Meta.IsEmpty() ? TEXT("") : TEXT("      ")) + FString::Printf(TEXT("%d MS"), Who.Ping);
            Label(48 + At.W - 40 - Width(19, Meta), At.Y + Centre(At.H, 19), 19, Meta,
                  bOn ? FLinearColor::Black : FLinearColor(1, 1, 1, .9f));
            break;
        }
        }
    }
    return Layer + 2;
}

// The riding HUD: the herd count, short notices and, for a new host, the gate chip.
class STrailHud final : public SLeafWidget
{
  public:
    SLATE_BEGIN_ARGS(STrailHud)
    {
    }
    SLATE_END_ARGS()
    void Construct(const FArguments&, UTrailMenuFeature* Owner)
    {
        Feature = Owner;
        SetVisibility(EVisibility::HitTestInvisible);
        Font = MakeShared<FStandaloneCompositeFont>(NAME_None,
                                                    FPaths::ProjectContentDir() / TEXT("Features/TrailMenu/Anton.ttf"),
                                                    EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
    }
    FVector2D ComputeDesiredSize(float) const override
    {
        return FVector2D(1600, 900);
    }
    int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
                  const FWidgetStyle&, bool) const override
    {
        using namespace TrailMenu;
        const UTrailMenuFeature* Owner = Feature.Get();
        if (!Owner || !Owner->InField() || Owner->IsMenuOpen())
            return Layer;
        const float S = FMath::Min(G.GetLocalSize().X / 1250.f, G.GetLocalSize().Y / 900.f);
        if (S <= 0)
            return Layer;
        const float Wide = G.GetLocalSize().X / S;
        const double Now = FPlatformTime::Seconds();
        auto Geo = [&](float X, float Y, float W, float H)
        { return G.ToPaintGeometry(FVector2f(W * S, H * S), FSlateLayoutTransform(FVector2f(X * S, Y * S))); };
        auto Box = [&](float X, float Y, float W, float H, FLinearColor Color)
        {
            FSlateDrawElement::MakeBox(Out, Layer, Geo(X, Y, W, H), FCoreStyle::Get().GetBrush("WhiteBrush"),
                                       ESlateDrawEffect::None, Color);
        };
        auto Label = [&](float X, float Y, float Size, const FString& Value, FLinearColor Color)
        {
            FSlateDrawElement::MakeText(Out, Layer + 1, Geo(X, Y, 1400, 120), Value, FSlateFontInfo(Font, Size * S),
                                        ESlateDrawEffect::None, Color);
        };
        const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
        auto Width = [&](float Size, const FString& Value)
        { return Measure->Measure(Value, FSlateFontInfo(Font, Size)).X; };

        // The count sits in the corner the menu's count uses, small enough to forget.
        const AGameStateBase* State = Owner->GetWorld()->GetGameState();
        const FString Count = FString::Printf(TEXT("%d IN THE FIELD"), State ? State->PlayerArray.Num() : 1);
        Box(40, 30, Width(20, Count) + 58, 42, Panel);
        Box(56, 46, 10, 10, Lime);
        Label(78, 33, 20, Count, FLinearColor::White);

        int Row = 0;
        for (const FNotice& N : Owner->Notices())
        {
            const float Age = float(Now - N.Shown);
            const float A = FMath::Clamp(float(NoticeLife - Age) / .4f, 0.f, 1.f) * FMath::Clamp(Age / .15f, 0.f, 1.f);
            const float Y = 80 + Row++ * 52;
            const float W = Width(21, N.Text) + 62;
            Box(40, Y, W, 44, FLinearColor(Panel.R, Panel.G, Panel.B, Panel.A * A));
            Box(58, Y + 17, 10, 10, FLinearColor(Lime.R, Lime.G, Lime.B, A));
            Label(82, Y + 3, 21, N.Text, FLinearColor(1, 1, 1, A));
        }

        if (Now < Owner->ChipUntil())
        {
            bool bCode = false;
            const FString Invite = Owner->InviteText(bCode);
            const FString Lead = TEXT("FIELD OPEN     "), Gate = (bCode ? FormatCode(Invite) : Invite) + TEXT("     "),
                          Hint = TEXT("[I]  INVITE");
            const float A = FMath::Clamp(float(Owner->ChipUntil() - Now) / .4f, 0.f, 1.f);
            const float W = Width(21, Lead) + Width(21, Gate) + Width(21, Hint) + 44;
            const float X = Wide - 40 - W;
            Box(X, 30, W, 46, FLinearColor(Panel.R, Panel.G, Panel.B, Panel.A * A));
            Label(X + 22, 34, 21, Lead, FLinearColor(1, 1, 1, A));
            Label(X + 22 + Width(21, Lead), 34, 21, Gate, FLinearColor(Lime.R, Lime.G, Lime.B, A));
            Label(X + 22 + Width(21, Lead) + Width(21, Gate), 34, 21, Hint, FLinearColor(1, 1, 1, .62f * A));
        }
        return Layer + 1;
    }

  private:
    TWeakObjectPtr<UTrailMenuFeature> Feature;
    TSharedPtr<FStandaloneCompositeFont> Font;
};

UTrailMenuFeature::UTrailMenuFeature()
{
    bEnabledByDefault = true;
}

void UTrailMenuFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    const ENetMode Mode = World.GetNetMode();
    if (World.WorldType != EWorldType::Game)
        return;
    if (Mode == NM_ListenServer || Mode == NM_DedicatedServer)
    {
        FString Options;
        for (const FString& Op : World.URL.Op)
            Options += TEXT("?") + Op;
        FActorSpawnParameters Params;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        if (auto* Field = World.SpawnActor<ATrailField>(Params))
            Field->FieldName = TrailMenu::FieldNameFrom(Options, World.GetMapName());
    }
    if (Mode == NM_DedicatedServer)
        return;
    if (Mode != NM_Standalone)
    {
        // A fresh field. Whatever happened before stays behind.
        TrailMenu::LastExit() = {};
        TrailMenu::Attempt() = {};
    }
    GEngine->OnNetworkFailure().AddUObject(this, &UTrailMenuFeature::OnNetworkFailure);
    World.GetTimerManager().SetTimer(WatchTimer, this, &UTrailMenuFeature::Watch, .25f, true);
    if (FApp::CanEverRender())
        World.GetTimerManager().SetTimer(Retry, this, &UTrailMenuFeature::Attach, .1f, true);
}

void UTrailMenuFeature::Attach()
{
    auto* PC = GetWorld()->GetFirstPlayerController();
    if (!PC || !PC->IsLocalController() || !PC->GetPawn() || !PC->InputComponent || !GetWorld()->GetGameViewport())
        return;
    Player = PC;
    TrailMenu::ApplyFrameLimitDefault();
    // The viewport survives client travel and may still be in the title screen input mode.
    PC->SetShowMouseCursor(false);
    PC->SetInputMode(FInputModeGameOnly());
    GetWorld()->GetTimerManager().ClearTimer(Retry);
    PC->InputComponent->BindKey(EKeys::Escape, IE_Pressed, this, &UTrailMenuFeature::Open);
    PC->InputComponent->BindKey(EKeys::Gamepad_Special_Right, IE_Pressed, this, &UTrailMenuFeature::Open);
    PC->InputComponent->BindKey(EKeys::Tab, IE_Pressed, this, &UTrailMenuFeature::OpenHerd);
    PC->InputComponent->BindKey(EKeys::I, IE_Pressed, this, &UTrailMenuFeature::OpenInvite);
    if (InField())
    {
        HudWidget = SNew(STrailHud, this);
        GetWorld()->GetGameViewport()->AddViewportWidgetContent(HudWidget.ToSharedRef(), 50);
    }
    if (IsHost())
    {
        bool bCanBindAll = false;
        const TSharedRef<FInternetAddr> Local =
            ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->GetLocalHostAddr(*GLog, bCanBindAll);
        LanAddress = FString::Printf(TEXT("%s:%d"), Local->IsValid() ? *Local->ToString(false) : TEXT("127.0.0.1"),
                                     GetWorld()->URL.Port);
        Chip = FPlatformTime::Seconds() + TrailMenu::ChipLife;
        UE_LOG(LogTemp, Display, TEXT("TrailMenu hosting %s at %s"), *FieldName(), *LanAddress);
    }
#if !UE_BUILD_SHIPPING
    if (TrailMenu::Flag(TEXT("TrailMenuReview")))
        RunReview();
#endif
    if (GetWorld()->GetNetMode() == NM_Standalone && GetWorld()->GetMapName() == TEXT("PineTrail"))
    {
        APawn* Horse = PC->GetPawn();
        Horse->SetActorRotation(FRotator(0, -130, 0));
        const FVector Origin = Horse->GetActorLocation() + FVector(-415, 0, 45);
        auto* Camera = GetWorld()->SpawnActor<ACameraActor>(Origin, FRotator(-3, -17, 0));
        Camera->GetCameraComponent()->SetFieldOfView(76);
        TitleCamera = Camera;
        PC->SetViewTarget(Camera);
        OpenAt(TrailMenu::EPage::Title);
        // A join that failed on the way out reloads the title. Say why.
        auto& A = TrailMenu::Attempt();
        if (A.Failure != TrailMenu::EFailure::None && FPlatformTime::Seconds() - A.When < 15 && Menu)
        {
            Menu->SetTarget(A.Target);
            Menu->Failed(A.Failure, A.Status);
        }
        A.Failure = TrailMenu::EFailure::None;
    }
#if !UE_BUILD_SHIPPING
    if (TrailMenu::Flag(TEXT("TrailMenuJoinProbe")))
        RunJoinProbe();
#endif
}

void UTrailMenuFeature::Watch()
{
    UWorld* World = GetWorld();
    const double Now = FPlatformTime::Seconds();
    Hud.RemoveAll([Now](const TrailMenu::FNotice& N) { return Now - N.Shown > TrailMenu::NoticeLife; });
    if (!World || World->GetNetMode() == NM_Standalone)
        return;
    ATrailField* Field = ATrailField::Find(World);
    const APlayerController* Local = World->GetFirstPlayerController();
    if (!Field || !Local || !Local->PlayerState)
        return;
    if (World->GetNetMode() == NM_ListenServer && Field->HostId == INDEX_NONE)
    {
        Field->HostId = Local->PlayerState->GetPlayerId();
        Field->ForceNetUpdate();
    }
    for (const TrailMenu::FRider& R : TrailMenu::Herd(*World))
        if (R.bHost)
            HostName = R.Name;
    TArray<FString> News;
    Herd.Update(*World, News);
    for (const FString& N : News)
        Notice(N);
    if (World->GetNetMode() != NM_Client)
        return;
    auto& Exit = TrailMenu::LastExit();
    if (Exit.Kind != TrailMenu::EExit::None)
        return;
    if (Field->SentHome.Contains(Local->PlayerState->GetPlayerId()))
        Exit = {TrailMenu::EExit::SentHome, Field->FieldName, HostName, TrailMenu::Joined()};
    else if (Field->bClosing)
        Exit = {TrailMenu::EExit::HostClosed, Field->FieldName, HostName, FString()};
    if (Exit.Kind != TrailMenu::EExit::None)
        UE_LOG(LogTemp, Display, TEXT("TrailMenu exit: %s"), *TrailMenu::ExitLine(Exit));
}

void UTrailMenuFeature::Notice(const FString& Text)
{
    Hud.Add({Text, FPlatformTime::Seconds()});
    while (Hud.Num() > 4)
        Hud.RemoveAt(0);
    UE_LOG(LogTemp, Display, TEXT("TrailMenu notice: %s"), *Text);
}

void UTrailMenuFeature::OnNetworkFailure(UWorld* World, UNetDriver* Driver, ENetworkFailure::Type Type,
                                         const FString& Error)
{
    UWorld* Mine = GetWorld();
    if (!Mine || (World && World != Mine))
        return;
    auto& A = TrailMenu::Attempt();
    const bool bPending = Driver && Driver->NetDriverName == NAME_PendingNetDriver;
    if (Mine->GetNetMode() == NM_Client && !bPending)
    {
        auto& Exit = TrailMenu::LastExit();
        if (Exit.Kind == TrailMenu::EExit::None)
        {
            Exit = {TrailMenu::EExit::Lost, FieldName(), HostName, TrailMenu::Joined()};
            UE_LOG(LogTemp, Display, TEXT("TrailMenu exit: %s"), *TrailMenu::ExitLine(Exit));
        }
        return;
    }
    if (Mine->GetNetMode() == NM_Standalone && A.bActive && A.Failure == TrailMenu::EFailure::None)
    {
        // The first failure is the specific one. A generic one follows it.
        A.Failure = TrailMenu::ClassifyFailure(Type, Error);
        A.When = FPlatformTime::Seconds();
        A.bActive = false;
        UE_LOG(LogTemp, Display, TEXT("TrailMenu join failed: %s (%s)"), ENetworkFailure::ToString(Type), *Error);
    }
}

void UTrailMenuFeature::Fail(TrailMenu::EFailure Failure, const FString& Status)
{
    auto& A = TrailMenu::Attempt();
    A.bActive = false;
    A.Failure = Failure;
    A.Status = Status;
    A.When = FPlatformTime::Seconds();
}

bool UTrailMenuFeature::InField() const
{
    return GetWorld() && (GetWorld()->GetNetMode() == NM_Client || GetWorld()->GetNetMode() == NM_ListenServer);
}

bool UTrailMenuFeature::IsHost() const
{
    return GetWorld() && GetWorld()->GetNetMode() == NM_ListenServer;
}

bool UTrailMenuFeature::IsMenuOpen() const
{
    return Menu.IsValid();
}

FString UTrailMenuFeature::FieldName() const
{
    if (const ATrailField* Field = ATrailField::Find(GetWorld()); Field && !Field->FieldName.IsEmpty())
        return Field->FieldName;
    return TrailMenu::FieldNameFrom(FString(), GetWorld() ? GetWorld()->GetMapName() : FString());
}

FString UTrailMenuFeature::InviteText(bool& bIsCode) const
{
    const FString Code = FFieldRides::Get().CodeNow();
    bIsCode = !Code.IsEmpty();
    if (bIsCode)
        return TrailMenu::NormalizeCode(Code);
    if (IsHost())
        return LanAddress;
    FString Ignored;
    bIsCode = TrailMenu::ParseTarget(TrailMenu::Joined(), Ignored) == TrailMenu::ETarget::Code;
    return TrailMenu::Joined();
}

FString UTrailMenuFeature::SuggestedFieldName() const
{
    FString Name;
    if (Player.IsValid())
        if (const UHorseLookComponent* Look = UHorseStylesFeature::LookOf(Player->GetPawn()))
            Name = Look->Displayed().Name;
    return Name.IsEmpty() ? FString(TEXT("THE BACK FIELD")) : TrailMenu::CleanFieldName(Name + TEXT("'S FIELD"));
}

void UTrailMenuFeature::OpenField(int32 Place, int32 Horses, const FString& Name)
{
    if (!Player.IsValid())
        return;
    const FString Options = TrailMenu::FieldOptions(Horses, Name);
    TrailMenu::Attempt() = {true, true, FString()};
    JoinStarted = FPlatformTime::Seconds();
    UE_LOG(LogTemp, Display, TEXT("TrailMenu opening a field: %s"), *Options);
    if (FFieldRides::Get().Online() && FFieldRides::Get().Host)
        FFieldRides::Get().Host(Options);
    else
        UGameplayStatics::OpenLevel(Player.Get(),
                                    FName(TrailMenu::Places()[FMath::Clamp(Place, 0, TrailMenu::Places().Num() - 1)].Map),
                                    true, TEXT("listen?") + Options);
}

bool UTrailMenuFeature::JoinField(const FString& Target, bool bCode, TrailMenu::EFailure& Failure)
{
    if (!Player.IsValid())
        return false;
    if (bCode && !(FFieldRides::Get().Online() && FFieldRides::Get().Join))
    {
        Failure = TrailMenu::EFailure::NotSetUp;
        return false;
    }
    TrailMenu::Attempt() = {true, false, Target};
    TrailMenu::Joined() = Target;
    TrailMenu::LastExit() = {};
    JoinStarted = FPlatformTime::Seconds();
    UE_LOG(LogTemp, Display, TEXT("TrailMenu riding over to %s"), *Target);
    if (bCode)
        FFieldRides::Get().Join(Target);
    else
        Player->ClientTravel(Target, TRAVEL_Absolute);
    return true;
}

void UTrailMenuFeature::CancelJoin()
{
    auto& A = TrailMenu::Attempt();
    A.bActive = false;
    if (FFieldRides::Get().IsBusy() && FFieldRides::Get().Leave)
        FFieldRides::Get().Leave();
    if (FWorldContext* Context = GEngine->GetWorldContextFromWorld(GetWorld()))
    {
        Context->TravelURL.Empty();
        if (Context->PendingNetGame)
            GEngine->CancelPending(GetWorld());
    }
}

int32 UTrailMenuFeature::JoinStep() const
{
    const FWorldContext* Context = GEngine->GetWorldContextFromWorld(GetWorld());
    const UPendingNetGame* Pending = Context ? Context->PendingNetGame.Get() : nullptr;
    if (!Pending)
        return 0;
    if (Pending->bSuccessfullyConnected)
        return 2;
    const UNetDriver* Driver = Pending->NetDriver;
    return Driver && Driver->ServerConnection && Driver->ServerConnection->GetConnectionState() == USOCK_Open ? 1 : 0;
}

void UTrailMenuFeature::LeaveField()
{
    ATrailField* Field = ATrailField::Find(GetWorld());
    if (IsHost() && Field)
    {
        const FString Name = FieldName();
        Field->Close(
            [Weak = TWeakObjectPtr<UTrailMenuFeature>(this), Name]()
            {
                if (!Weak.IsValid())
                    return;
                TrailMenu::LastExit() = {TrailMenu::EExit::Closed, Name};
                Weak->TravelToTitle();
            });
        return;
    }
    TrailMenu::LastExit() = {TrailMenu::EExit::Left, FieldName(), HostName, TrailMenu::Joined()};
    TravelToTitle();
}

void UTrailMenuFeature::TravelToTitle()
{
    if (FFieldRides::Get().Online() && FFieldRides::Get().Leave)
        FFieldRides::Get().Leave();
    if (Player.IsValid())
        UGameplayStatics::OpenLevel(Player.Get(), FName(TrailMenu::TitleMap()));
}

void UTrailMenuFeature::SendHome(APlayerState* Rider)
{
    if (ATrailField* Field = ATrailField::Find(GetWorld()); Field && IsHost() && Rider)
        Field->SendHome(Rider);
}

void UTrailMenuFeature::OpenAt(TrailMenu::EPage Page)
{
    if (Menu || !Player.IsValid())
        return;
    Menu = SNew(STrailMenu, this, Player.Get(), TitleCamera.IsValid());
    if (Page != TrailMenu::EPage::Title && Page != TrailMenu::EPage::Session)
        Menu->SetEntry(Page);
    GetWorld()->GetGameViewport()->AddViewportWidgetContent(Menu.ToSharedRef(), 100);
    Player->FlushPressedKeys();
    Player->SetShowMouseCursor(true);
    Player->SetInputMode(
        FInputModeUIOnly().SetWidgetToFocus(Menu).SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock));
}

void UTrailMenuFeature::OpenHerd()
{
    if (InField())
        OpenAt(TrailMenu::EPage::Herd);
}

void UTrailMenuFeature::OpenInvite()
{
    if (InField())
        OpenAt(TrailMenu::EPage::Invite);
}

void UTrailMenuFeature::Ride()
{
    if (!Player.IsValid() || !Player->GetPawn())
        return;
    if (TitleCamera.IsValid())
    {
        Player->GetPawn()->SetActorRotation(FRotator::ZeroRotator);
        Player->SetViewTarget(Player->GetPawn());
        TitleCamera->Destroy();
        TitleCamera.Reset();
    }
    if (Menu)
        GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(Menu.ToSharedRef());
    Menu.Reset();
    Player->SetShowMouseCursor(false);
    Player->SetInputMode(FInputModeGameOnly());
}

void UTrailMenuFeature::AddSessionEntry(const FString& Label, TFunction<void()> Run)
{
    for (auto& Entry : SessionEntries)
        if (Entry.Key == Label)
        {
            Entry.Value = MoveTemp(Run);
            return;
        }
    SessionEntries.Emplace(Label, MoveTemp(Run));
}

void UTrailMenuFeature::RemoveSessionEntry(const FString& Label)
{
    SessionEntries.RemoveAll([&](const auto& Entry) { return Entry.Key == Label; });
}

bool UTrailMenuFeature::CanReincarnate() const
{
    return GetWorld() && GetWorld()->GetSubsystem<UHorseStylesFeature>() != nullptr;
}

bool UTrailMenuFeature::Restyle(TFunction<void(bool bStamped)> Done)
{
    auto* Styles = GetWorld()->GetSubsystem<UHorseStylesFeature>();
    if (!Styles || !Player.IsValid() || !Menu)
        return false;
    // The office takes the left of the screen. Keep the menu, and anything typed in it, for later.
    Menu->SetVisibility(EVisibility::Collapsed);
    if (Styles->OpenOffice(*Player, MoveTemp(Done)))
        return true;
    Menu->SetVisibility(EVisibility::Visible);
    return false;
}

void UTrailMenuFeature::ShowMenu()
{
    if (!Menu || !Player.IsValid())
        return;
    Menu->SetVisibility(EVisibility::Visible);
    Player->SetShowMouseCursor(true);
    Player->SetInputMode(
        FInputModeUIOnly().SetWidgetToFocus(Menu).SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock));
}

void UTrailMenuFeature::FirstLook(TFunction<void()> Then)
{
    // Scripted runs must not wait on a form.
    const bool bSkip = UHorseStylesFeature::HasSavedLook() || TrailMenu::Flag(TEXT("TrailMenuJoinProbe")) ||
                       TrailMenu::Flag(TEXT("TrailMenuReview"));
    if (bSkip || !Restyle(
                     [this, Then](bool bStamped)
                     {
                         ShowMenu();
                         if (bStamped)
                             Then();
                     }))
        Then();
}

void UTrailMenuFeature::Reincarnate(bool bBackToMenu)
{
    Restyle(
        [this, bBackToMenu](bool)
        {
            if (bBackToMenu)
                ShowMenu();
            else
                Ride();
        });
}

void UTrailMenuFeature::Deinitialize()
{
    if (GEngine)
        GEngine->OnNetworkFailure().RemoveAll(this);
    if (UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr)
    {
        if (Menu)
            Viewport->RemoveViewportWidgetContent(Menu.ToSharedRef());
        if (HudWidget)
            Viewport->RemoveViewportWidgetContent(HudWidget.ToSharedRef());
    }
    Menu.Reset();
    HudWidget.Reset();
    Super::Deinitialize();
}

#if !UE_BUILD_SHIPPING
namespace
{
void PressKey(FKey K)
{
    if (TrailMenu::Flag(TEXT("TrailMenuGamepadProbe")))
    {
        if (K == EKeys::Down) K = EKeys::Gamepad_DPad_Down;
        else if (K == EKeys::Up) K = EKeys::Gamepad_DPad_Up;
        else if (K == EKeys::Enter) K = EKeys::Gamepad_FaceButton_Bottom;
        else if (K == EKeys::Escape) K = EKeys::Gamepad_Special_Right;
    }
    FKeyEvent E(K, FModifierKeysState(), 0, false, 0, 0);
    FSlateApplication::Get().ProcessKeyDownEvent(E);
    FSlateApplication::Get().ProcessKeyUpEvent(E);
}
} // namespace

void UTrailMenuFeature::RunJoinProbe()
{
    // A fresh subsystem is created on every travel. Advance only after possession.
    static int Stage = 0;
    static bool bOfficeChecked = false;
    static bool bRumbleChecked = false;
    static bool bKeysChecked = false;
    FTimerHandle Timer;
    GetWorld()->GetTimerManager().SetTimer(
        Timer,
        FTimerDelegate::CreateWeakLambda(
            this,
            [this, Frame = 0]() mutable
            {
                if (++Frame == 24)
                {
                    UE_LOG(LogTemp, Error, TEXT("TrailMenuJoinProbe FAIL at stage %d"), Stage);
                    FPlatformMisc::RequestExit(false);
                    return;
                }
                if (Stage == 0 && Menu && Menu->IsTitle() && TrailMenu::Flag(TEXT("TrailMenuRumbleProbe")) && !bRumbleChecked)
                {
                    Menu->Select(TEXT("SETTINGS"));
                    PressKey(EKeys::Enter);
                    if (!Menu || Menu->GetPage() != TrailMenu::EPage::Settings)
                        return;
                    for (int I = 0; I < 8; ++I)
                        PressKey(EKeys::Down);
                    if (!Menu->HasSelectedRow(TEXT("CONTROLLER VIBRATION")))
                    {
                        UE_LOG(LogTemp, Error, TEXT("TrailMenuJoinProbe FAIL: controller navigation missed vibration"));
                        FPlatformMisc::RequestExit(false);
                        return;
                    }
                    PressKey(EKeys::Gamepad_DPad_Right);
                    if (!FMath::IsNearlyEqual(GameFeelFeedback::Strength(), 1.f))
                    {
                        UE_LOG(LogTemp, Error, TEXT("TrailMenuJoinProbe FAIL: vibration setting did not change"));
                        FPlatformMisc::RequestExit(false);
                        return;
                    }
                    PressKey(EKeys::Gamepad_FaceButton_Right);
                    bRumbleChecked = true;
                }
                else if (Stage == 0 && Menu && Menu->IsTitle() && TrailMenu::Flag(TEXT("TrailMenuKeysProbe")) && !bKeysChecked)
                {
                    Menu->Select(TEXT("SETTINGS"));
                    PressKey(EKeys::Enter);
                    if (!Menu || Menu->GetPage() != TrailMenu::EPage::Settings)
                        return;
                    Menu->Select(TEXT("PADDOCK KEYS"));
                    PressKey(EKeys::Enter);
                    if (!Menu || Menu->GetPage() != TrailMenu::EPage::PaddockKeys)
                        return;
                    const FString Dir = FPaths::ProjectDir() / TEXT("ValidationCaptures/Local/TrailMenu");
                    IFileManager::Get().MakeDirectory(*Dir, true);
                    FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(Dir / TEXT("PaddockKeys1")), true, true);
                    Stage = 11;
                }
                else if (Stage == 11 && Menu && Menu->GetPage() == TrailMenu::EPage::PaddockKeys)
                {
                    using PaddockControls::EAction;
                    Menu->Select(TEXT("RELEASE"));
                    PressKey(EKeys::Enter);
                    PressKey(EKeys::W); // Reserved movement key.
                    PressKey(EKeys::G); // Already used by bite.
                    if (PaddockControls::Current().Get(EAction::Release) != EKeys::X)
                    {
                        UE_LOG(LogTemp, Error, TEXT("TrailMenuJoinProbe FAIL: reserved or duplicate key accepted"));
                        FPlatformMisc::RequestExit(false);
                        return;
                    }
                    PressKey(EKeys::M);
                    Menu->Select(TEXT("BITE / DROP"));
                    PressKey(EKeys::Enter);
                    PressKey(EKeys::Escape); // Cancel without changing the binding.
                    if (PaddockControls::Current().Get(EAction::Release) != EKeys::M ||
                        PaddockControls::Current().Get(EAction::Bite) != EKeys::G)
                    {
                        UE_LOG(LogTemp, Error, TEXT("TrailMenuJoinProbe FAIL: key change or cancel"));
                        FPlatformMisc::RequestExit(false);
                        return;
                    }
                    Menu->Select(TEXT("MORE KEYS"));
                    PressKey(EKeys::Enter);
                    Menu->Select(TEXT("MORE KEYS"));
                    PressKey(EKeys::Enter);
                    const FString Dir = FPaths::ProjectDir() / TEXT("ValidationCaptures/Local/TrailMenu");
                    FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(Dir / TEXT("PaddockKeys2")), true, true);
                    Stage = 12;
                }
                else if (Stage == 12 && Menu && Menu->GetPage() == TrailMenu::EPage::PaddockKeys)
                {
                    using PaddockControls::EAction;
                    Menu->Select(TEXT("RESET KEYS"));
                    PressKey(EKeys::Enter);
                    const bool FirstPressKeptKeys = PaddockControls::Current().Get(EAction::Release) == EKeys::M;
                    PressKey(EKeys::Enter);
                    const bool Reset = PaddockControls::Current().Get(EAction::Release) == EKeys::X;
                    Menu->Select(TEXT("FIRST KEYS"));
                    PressKey(EKeys::Enter);
                    Menu->Select(TEXT("RELEASE"));
                    PressKey(EKeys::Enter);
                    PressKey(EKeys::M); // Leave a non-default mapping in the isolated config.
                    if (!FirstPressKeptKeys || !Reset || PaddockControls::Current().Get(EAction::Release) != EKeys::M)
                    {
                        UE_LOG(LogTemp, Error, TEXT("TrailMenuJoinProbe FAIL: key reset confirmation"));
                        FPlatformMisc::RequestExit(false);
                        return;
                    }
                    PressKey(EKeys::Escape);
                    PressKey(EKeys::Escape);
                    bKeysChecked = true;
                    Stage = 0;
                }
                else if (Stage == 0 && Menu && Menu->IsTitle() && TrailMenu::Flag(TEXT("TrailMenuGamepadProbe")) && !bOfficeChecked)
                {
                    if (!Restyle([this](bool) { ShowMenu(); }))
                    {
                        UE_LOG(LogTemp, Error, TEXT("TrailMenuJoinProbe FAIL: controller could not open office"));
                        FPlatformMisc::RequestExit(false);
                        return;
                    }
                    Stage = 10; // Wait for Slate to focus the newly added office.
                }
                else if (Stage == 10)
                {
                    auto* Styles = GetWorld()->GetSubsystem<UHorseStylesFeature>();
                    auto Office = Styles ? Styles->GetOffice() : nullptr;
                    PressKey(EKeys::Down); // Name
                    PressKey(EKeys::Gamepad_DPad_Right); // Suggested name
                    const bool Named = Office && !Office->Current().Name.IsEmpty();
                    PressKey(EKeys::Enter); // Model
                    const bool PreviousModel = Office && Office->Current().bClassic;
                    PressKey(EKeys::Gamepad_DPad_Right);
                    const bool Changed = Office && Office->Current().bClassic != PreviousModel;
                    PressKey(EKeys::Gamepad_FaceButton_Right); // Cancel without saving
                    if (!Named || !Changed || !Styles || Styles->GetOffice() || !Menu)
                    {
                        UE_LOG(LogTemp, Error, TEXT("TrailMenuJoinProbe FAIL: controller office navigation (name %d, model %d)"), Named, Changed);
                        FPlatformMisc::RequestExit(false);
                        return;
                    }
                    bOfficeChecked = true;
                    Stage = 0;
                }
                else if (Stage == 0 && Menu && Menu->IsTitle())
                {
                    // JOIN FRIENDS is the third title row.
                    PressKey(EKeys::Down);
                    PressKey(EKeys::Down);
                    PressKey(EKeys::Enter);
                    if (TrailMenu::Flag(TEXT("TrailMenuGamepadProbe")))
                    {
                        if (!Menu || Menu->GetPage() != TrailMenu::EPage::Join)
                            return;
                        PressKey(EKeys::Gamepad_FaceButton_Right);
                        if (!Menu || !Menu->IsTitle())
                            return;
                        PressKey(EKeys::Down);
                        PressKey(EKeys::Down);
                        PressKey(EKeys::Enter);
                    }
                    PressKey(EKeys::Enter); // reject the empty address
                    if (!Menu || !Menu->RejectedAddress())
                        return;
                    // A rejected action must leave the typed value editable without
                    // navigating back from RIDE OVER, and editing clears the error.
                    for (TCHAR C : FString(TEXT("BAD")))
                        FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(C, FModifierKeysState(), 0, false));
                    Menu->Select(TEXT("RIDE OVER"));
                    PressKey(EKeys::Enter);
                    if (!Menu->JoinCorrectionState(TEXT("BAD"), true))
                    {
                        UE_LOG(LogTemp, Error, TEXT("TrailMenuJoinProbe FAIL: rejected address was not focused for correction"));
                        FPlatformMisc::RequestExit(false);
                        return;
                    }
                    PressKey(EKeys::BackSpace);
                    if (!Menu->JoinCorrectionState(TEXT("BA"), false))
                    {
                        UE_LOG(LogTemp, Error, TEXT("TrailMenuJoinProbe FAIL: editing a rejected address"));
                        FPlatformMisc::RequestExit(false);
                        return;
                    }
                    PressKey(EKeys::Delete);
                    int32 ProbePort = 19846;
                    FParse::Value(FCommandLine::Get(), TEXT("TrailProbePort="), ProbePort);
                    for (TCHAR C : FString::Printf(TEXT("127.0.0.1:%d"), ProbePort))
                        FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(C, FModifierKeysState(), 0, false));
                    ++Stage;
                    PressKey(EKeys::Enter);
                }
                else if (Stage == 1 && GetWorld()->GetNetMode() == NM_Client && !Menu)
                {
                    ++Stage;
                    PressKey(EKeys::Escape);
                }
                else if (Stage == 2 && Menu && !Menu->IsTitle())
                {
                    const FString CaptureDir = FPaths::ProjectDir() / TEXT("ValidationCaptures/Local/TrailMenu");
                    IFileManager::Get().MakeDirectory(*CaptureDir, true);
                    FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(CaptureDir / TEXT("TrailOnline")), true, true);
                    ++Stage;
                }
                else if (Stage == 3 && Menu)
                {
                    // LEAVE THE FIELD is the last row. Its confirmation starts on STAY.
                    PressKey(EKeys::Up);
                    PressKey(EKeys::Enter);
                    if (!Menu || Menu->GetPage() != TrailMenu::EPage::Leave)
                        return;
                    PressKey(EKeys::Up);
                    ++Stage;
                    PressKey(EKeys::Enter);
                }
                else if (Stage == 4 && Menu && Menu->IsTitle() && GetWorld()->GetNetMode() == NM_Standalone)
                {
                    const FString Why = TrailMenu::ExitLine(TrailMenu::LastExit());
                    if (!Why.StartsWith(TEXT("YOU LEFT")) || !TrailMenu::CanRideBack(TrailMenu::LastExit()))
                    {
                        UE_LOG(LogTemp, Error, TEXT("TrailMenuJoinProbe FAIL: the title said '%s'"), *Why);
                    }
                    else
                    {
                        UE_LOG(LogTemp, Display,
                               TEXT("TrailMenuJoinProbe PASS: joined, opened the session menu and left ('%s')"), *Why);
                    }
                    FPlatformMisc::RequestExit(false);
                }
            }),
        .6f, true, 1.2f);
}

void UTrailMenuFeature::RunReview()
{
    // One scripted pass over every page, carried across the travel into a hosted field. Each world
    // gets a fresh subsystem; the step lives in a static.
    using TrailMenu::EPage;
    static int Step = 0;
    static double Waited = 0;
    FTimerHandle Review;
    GetWorld()->GetTimerManager().SetTimer(
        Review,
        FTimerDelegate::CreateWeakLambda(
            this,
            [this]()
            {
                auto Shot = [](const TCHAR* Name)
                {
                    const FString Dir = FPaths::ProjectDir() / TEXT("ValidationCaptures/Local/TrailMenu");
                    IFileManager::Get().MakeDirectory(*Dir, true);
                    FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(Dir / Name), true, true);
                };
                auto Page = [this](EPage P)
                {
                    if (!Menu)
                        OpenAt(P);
                    else
                        Menu->Show(P);
                };
                const int Now = Step++;
                switch (Now)
                {
                // Over the title.
                case 0:
                    break;
                case 1:
                    Shot(TEXT("TrailStart"));
                    break;
                case 2:
                    TrailMenu::LastExit() = {TrailMenu::EExit::Lost, TEXT("SAMI'S FIELD"), TEXT("SAMI"),
                                             TEXT("192.168.1.20:7777")};
                    Page(EPage::Title);
                    break;
                case 3:
                    Shot(TEXT("TrailTitleRideBack"));
                    break;
                case 4:
                    TrailMenu::LastExit() = {TrailMenu::EExit::SentHome, TEXT("SAMI'S FIELD"), TEXT("SAMI")};
                    break;
                case 5:
                    Shot(TEXT("TrailTitleSentHome"));
                    break;
                case 6:
                    TrailMenu::LastExit() = {};
                    Page(EPage::Join);
                    Menu->Type(TEXT("192.168.1.20:7777"), true);
                    Menu->SetTarget(TEXT("192.168.1.20:7777"));
                    break;
                case 7:
                    Shot(TEXT("TrailJoin"));
                    break;
                case 8:
                    Menu->Failed(TrailMenu::EFailure::Full, FString());
                    break;
                case 9:
                    Shot(TEXT("TrailFailFull"));
                    break;
                case 10:
                    Menu->Failed(TrailMenu::EFailure::OldClient, FString());
                    break;
                case 11:
                    Shot(TEXT("TrailFailVersion"));
                    break;
                case 12:
                    Menu->Failed(TrailMenu::EFailure::NobodyCame, FString());
                    break;
                case 13:
                    Shot(TEXT("TrailFailNobody"));
                    break;
                case 14:
                    Menu->SetTarget(TEXT("H7K3QX"));
                    Menu->Failed(TrailMenu::EFailure::NotSetUp, FString());
                    break;
                case 15:
                    Shot(TEXT("TrailFailNotSetUp"));
                    break;
                case 16:
                    // A documentation address: nobody answers, so the page stays on its first step.
                    Page(EPage::Join);
                    Menu->Type(TEXT("192.0.2.1:7777"), true);
                    PressKey(EKeys::Enter);
                    break;
                case 17:
                    Shot(TEXT("TrailRidingOver"));
                    break;
                case 18:
                    CancelJoin();
                    Page(EPage::Settings);
                    break;
                case 19:
                    Shot(TEXT("TrailSettings"));
                    break;
                case 20:
                    Page(EPage::Open);
                    break;
                case 21:
                    Shot(TEXT("TrailOpenField"));
                    break;
                case 22:
                    Menu->Select(TEXT("FIELD NAME"));
                    break;
                case 23:
                    Shot(TEXT("TrailOpenFieldName"));
                    break;
                case 24:
                    Menu->Select(TEXT("OPEN THE GATE"));
                    Menu->Activate();
                    break;
                // In the hosted field, after the travel.
                case 25:
                    if (!IsHost() || TrailMenu::Herd(*GetWorld()).Num() < 3)
                    {
                        // Wait for the review's guests, or give up after a while.
                        Waited += .42;
                        Step = Waited < 60 || !IsHost() ? 25 : 26;
                    }
                    break;
                case 26:
                {
                    // Give the guests looks and names, as the office would have.
                    FRandomStream Dice(7);
                    const TCHAR* Names[] = {TEXT("SAMI"), TEXT("NOOR"), TEXT("JUMA")};
                    int I = 0;
                    if (AGameModeBase* Mode = GetWorld()->GetAuthGameMode())
                        Mode->ChangeName(Player.Get(), TEXT("BAYLEY"), false);
                    // Stand the guests a little way up the trail, where the camera can see them.
                    const APawn* Host = Player.IsValid() ? Player->GetPawn() : nullptr;
                    for (const TrailMenu::FRider& R : TrailMenu::Herd(*GetWorld()))
                    {
                        APawn* Guest = R.State.IsValid() ? R.State->GetPawn() : nullptr;
                        if (!Guest || !Host || R.bYou)
                            continue;
                        const FVector Ahead = Host->GetActorForwardVector() * (650 + 300 * I) +
                                              Host->GetActorRightVector() * (I % 2 ? 160 : -140) + FVector(0, 0, 40);
                        Guest->SetActorLocation(Host->GetActorLocation() + Ahead, false, nullptr,
                                                ETeleportType::TeleportPhysics);
                        ++I;
                    }
                    I = 0;
                    for (const TrailMenu::FRider& R : TrailMenu::Herd(*GetWorld()))
                        if (UHorseLookComponent* Look = UHorseStylesFeature::LookOf(R.State.IsValid() ? R.State->GetPawn() : nullptr))
                        {
                            FHorseLook Next = HorseLook::Random(Dice);
                            Next.Name = R.bYou ? TEXT("BAYLEY") : Names[I++ % 3];
                            Look->Look = Next;
                        }
                    // The guests' arrivals used their machine names. Show them as the herd now knows them.
                    Hud.Reset();
                    Notice(TEXT("SAMI TROTTED IN"));
                    Notice(TEXT("NOOR TROTTED IN"));
                    Chip = FPlatformTime::Seconds() + TrailMenu::ChipLife;
                    break;
                }
                case 27:
                    Shot(TEXT("TrailFieldHud"));
                    break;
                case 28:
                    OpenAt(EPage::Session);
                    break;
                case 29:
                    Shot(TEXT("TrailSessionHost"));
                    break;
                case 30:
                    Page(EPage::Herd);
                    if (Menu)
                        Menu->SelectRider(true);
                    break;
                case 31:
                    Shot(TEXT("TrailHerd"));
                    break;
                case 32:
                    if (Menu)
                        Menu->Activate();
                    break;
                case 33:
                    Shot(TEXT("TrailSendHome"));
                    break;
                case 34:
                    Page(EPage::Invite);
                    break;
                case 35:
                    Shot(TEXT("TrailInvite"));
                    break;
                case 36:
                    Page(EPage::Leave);
                    break;
                case 37:
                    Shot(TEXT("TrailCloseField"));
                    break;
                case 38:
                    Page(EPage::Controls);
                    break;
                case 39:
                    Shot(TEXT("TrailControls"));
                    break;
                case 40:
                    TrailMenu::bReviewGuest = true;
                    Page(EPage::Session);
                    break;
                case 41:
                    Shot(TEXT("TrailSessionGuest"));
                    break;
                case 42:
                    Page(EPage::Leave);
                    break;
                case 43:
                    Shot(TEXT("TrailLeaveField"));
                    break;
                case 44:
                    TrailMenu::bReviewGuest = false;
                    Page(EPage::Herd);
                    if (Menu)
                        Menu->SelectRider(true);
                    break;
                case 45:
                    // Send a guest home for real, then ride to see the notice.
                    if (Menu)
                    {
                        Menu->Activate();
                        Menu->Select(TEXT("SEND HOME"));
                        Menu->Activate();
                    }
                    break;
                case 46:
                    Ride();
                    break;
                case 51:
                    Shot(TEXT("TrailSentHomeNotice"));
                    break;
                case 52:
                    if (!CanReincarnate())
                        Step = 58;
                    else
                    {
                        OpenAt(EPage::Session);
                        Reincarnate(true);
                    }
                    break;
                case 54:
                    Shot(TEXT("RebirthOffice"));
                    break;
                case 55:
                    if (auto* Styles = GetWorld()->GetSubsystem<UHorseStylesFeature>(); Styles && Styles->GetOffice())
                        Styles->GetOffice()->SurpriseMe();
                    break;
                case 56:
                    Shot(TEXT("RebirthOfficeSurprise"));
                    break;
                case 57:
                    // Back out, so the review leaves the player's saved look alone.
                    if (auto* Styles = GetWorld()->GetSubsystem<UHorseStylesFeature>(); Styles && Styles->GetOffice())
                        Styles->GetOffice()->Cancel();
                    break;
                case 58:
                    if (Menu)
                        Ride();
                    LeaveField();
                    break;
                case 59:
                    // Still travelling: wait for the title.
                    if (IsHost() || !Menu || !Menu->IsTitle())
                        Step = 59;
                    break;
                case 61:
                    Shot(TEXT("TrailTitleClosed"));
                    break;
                case 62:
                    Page(EPage::Join);
                    Menu->Type(TEXT("BAD"), true);
                    Menu->Select(TEXT("RIDE OVER"));
                    Menu->Activate();
                    break;
                case 63:
                    Shot(TEXT("TrailJoinInvalid"));
                    break;
                case 64:
                    FPlatformMisc::RequestExit(false);
                    break;
                default:
                    break;
                }
            }),
        .42f, true, 2.f);
}
#endif
