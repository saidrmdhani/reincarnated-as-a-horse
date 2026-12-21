#include "Features/HorseStyles/RebirthOffice.h"
#include "Features/HorseStyles/HorseLookComponent.h"
#include "Features/HorseStyles/HorseStyles.h"
#include "Fonts/CompositeFont.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

namespace RebirthOffice
{
const FLinearColor Lime(.63f, 1.f, .003f);
const FLinearColor Dim(1, 1, 1, .62f);
constexpr float Top = 208, Step = 44, Left = 48, Width = 540, RowHeight = 40, Values = 250;
const TCHAR* Labels[] = {TEXT("PAST LIFE"), TEXT("NAME"),       TEXT("MODEL"), TEXT("COAT"),        TEXT("MANE & LEGS"),
                         TEXT("MARKINGS"),  TEXT("HEAD"),       TEXT("FACE"),        TEXT("NECK"),
                         TEXT("BACK"),      TEXT("SURPRISE ME"), TEXT("STAMP & RIDE")};
const TCHAR* NameQuips[] = {TEXT("A STRONG NAME. THE GOATS WILL RESPECT IT."), TEXT("THE OFFICE HAS FILED WORSE."),
                            TEXT("IT HAS A CERTAIN NEIGH-BILITY."),
                            TEXT("SHORT, PROUD AND EASY TO SHOUT ACROSS A FIELD.")};
const TCHAR* SurpriseQuips[] = {TEXT("THE OFFICE HAS DECIDED. APPEALS TAKE 400 YEARS."),
                                TEXT("THE DICE WERE CONSULTED. THE DICE ARE TIRED."),
                                TEXT("A BOLD NEW YOU. NO REFUNDS."), TEXT("FATE PICKED THIS. FATE HAS ODD TASTE.")};
} // namespace RebirthOffice

void SRebirthOffice::Construct(const FArguments&, UHorseStylesFeature* Owner, UHorseLookComponent* InHorse,
                               bool bFirstVisit)
{
    Feature = Owner;
    Horse = InHorse;
    bFirst = bFirstVisit;
    // Start from what the rider sees, including a saved look the server has not confirmed yet.
    Draft = InHorse->Displayed();
    // The wardrobe owns the outfit, which H, J, K and L may have changed since the last stamp.
    if (const auto* Clothes = InHorse->GetOwner()->FindComponentByClass<UHorseWardrobe>())
        HorseLook::WearOutfit(Draft, Clothes->ShownOutfit());
    SeenRefusals = InHorse->RefusalCount();
    Dice.Initialize(static_cast<int32>(FPlatformTime::Cycles()));
    Font = MakeShared<FStandaloneCompositeFont>(NAME_None, FPaths::ProjectContentDir() / TEXT("Features/TrailMenu/Anton.ttf"),
                                                EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
    Say(bFirst ? TEXT("WELCOME BACK TO LIFE. PLEASE FILL IN EVERYTHING. OR GUESS.")
               : TEXT("BACK SO SOON? THE OFFICE NEVER CLOSES."));
    RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateSP(this, &SRebirthOffice::Animate));
    Show();
}

void SRebirthOffice::Show()
{
    if (Horse.IsValid())
    {
        // Half-typed names may end in a space. Preview what would be stamped.
        FHorseLook Clean = Draft;
        Clean.Name = HorseLook::CleanName(Clean.Name);
        Horse->Preview(Clean);
    }
    Invalidate(EInvalidateWidgetReason::Paint);
}

void SRebirthOffice::Say(const FString& Line)
{
    Quip = Line;
    Invalidate(EInvalidateWidgetReason::Paint);
}

void SRebirthOffice::Select(ERow Row)
{
    Selected = Row;
    Invalidate(EInvalidateWidgetReason::Paint);
}

void SRebirthOffice::Change(int32 Delta)
{
    using namespace HorseLook;
    auto Cycle = [Delta](uint8& Choice, int32 Num)
    { Choice = static_cast<uint8>(((static_cast<int32>(Choice) + Delta) % Num + Num) % Num); };
    switch (Selected)
    {
    case PastLife:
        Cycle(Draft.PastLife, PastLives().Num());
        Say(PastLives()[Draft.PastLife].Quip);
        break;
    case Name:
    {
        const int32 Num = Names().Num();
        const int32 From = Suggestion == INDEX_NONE ? (Delta > 0 ? -1 : 0) : Suggestion;
        Suggestion = ((From + Delta) % Num + Num) % Num;
        Draft.Name = Names()[Suggestion];
        Say(RebirthOffice::NameQuips[Suggestion % UE_ARRAY_COUNT(RebirthOffice::NameQuips)]);
        break;
    }
    case Model:
        Draft.bClassic = !Draft.bClassic;
        Say(TEXT("SAME HORSE. NEW PORTRAIT."));
        break;
    case Coat:
        Cycle(Draft.Coat, Coats().Num());
        // Each coat arrives with its usual mane. The next line can change it.
        Draft.Mane = Coats()[Draft.Coat].Mane;
        Say(Coats()[Draft.Coat].Quip);
        break;
    case Mane:
        Cycle(Draft.Mane, Manes().Num());
        Say(Manes()[Draft.Mane].Quip);
        break;
    case Markings:
        Cycle(Draft.Markings, HorseLook::Markings().Num());
        Say(HorseLook::Markings()[Draft.Markings].Quip);
        break;
    case Head:
    case Face:
    case Neck:
    case Back:
    {
        const auto Slot = static_cast<EHorseSlot>(Selected - Head);
        uint8 Choice = Get(Draft, Slot);
        Cycle(Choice, Wear(Slot).Num());
        Set(Draft, Slot, Choice);
        Say(Wear(Slot)[Choice].Quip);
        break;
    }
    default:
        return;
    }
    Show();
}

void SRebirthOffice::SurpriseMe()
{
    if (IsStamping())
        return;
    Draft = HorseLook::Random(Dice);
    Suggestion = INDEX_NONE;
    Say(RebirthOffice::SurpriseQuips[Dice.RandRange(0, static_cast<int32>(UE_ARRAY_COUNT(RebirthOffice::SurpriseQuips)) - 1)]);
    Show();
}

void SRebirthOffice::StampIt()
{
    if (IsStamping())
        return;
    Draft.Name = HorseLook::CleanName(Draft.Name);
    FString Why;
    if (!HorseLook::Check(Draft, Why))
    {
        Say(Why);
        return;
    }
    StampTime = 0;
    Selected = Stamp;
    Say(Draft.Name.IsEmpty() ? FString(TEXT("APPROVED. WELCOME BACK TO LIFE."))
                             : FString::Printf(TEXT("APPROVED. WELCOME BACK TO LIFE, %s."), *Draft.Name));
    Show();
}

void SRebirthOffice::Cancel()
{
    if (IsStamping())
        return;
    // Closing removes this widget from the viewport. Stay alive until the call returns.
    TSharedRef<SRebirthOffice> Self = SharedThis(this);
    if (auto* Owner = Feature.Get())
        Owner->CloseOffice(false, Draft);
}

EActiveTimerReturnType SRebirthOffice::Animate(double, float DeltaTime)
{
    TSharedRef<SRebirthOffice> Self = SharedThis(this);
    auto* Owner = Feature.Get();
    if (!Owner)
        return EActiveTimerReturnType::Stop;
    Clock += DeltaTime;
    Owner->Frame(DeltaTime, Turn);
    Turn = 0;
    if (Horse.IsValid() && Horse->RefusalCount() != SeenRefusals)
    {
        SeenRefusals = Horse->RefusalCount();
        Say(Horse->Refusal());
    }
    if (StampTime >= 0)
    {
        StampTime += DeltaTime;
        if (StampTime > .95f)
        {
            Owner->CloseOffice(true, Draft);
            return EActiveTimerReturnType::Stop;
        }
    }
    Invalidate(EInvalidateWidgetReason::Paint);
    return EActiveTimerReturnType::Continue;
}

FReply SRebirthOffice::OnKeyDown(const FGeometry&, const FKeyEvent& Event)
{
    if (IsStamping())
        return FReply::Handled();
    const FKey Key = Event.GetKey();
    if (Key == EKeys::Escape || Key == EKeys::Gamepad_FaceButton_Right || Key == EKeys::Gamepad_Special_Right)
        Cancel();
    else if (Key == EKeys::Up || Key == EKeys::Down || Key == EKeys::Gamepad_DPad_Up || Key == EKeys::Gamepad_DPad_Down ||
             Key == EKeys::Gamepad_LeftStick_Up || Key == EKeys::Gamepad_LeftStick_Down)
        Select(static_cast<ERow>((Selected + (Key == EKeys::Down || Key == EKeys::Gamepad_DPad_Down || Key == EKeys::Gamepad_LeftStick_Down ? 1 : Count - 1)) % Count));
    else if (Key == EKeys::Left || Key == EKeys::Right || Key == EKeys::Gamepad_DPad_Left || Key == EKeys::Gamepad_DPad_Right ||
             Key == EKeys::Gamepad_LeftStick_Left || Key == EKeys::Gamepad_LeftStick_Right)
        Change(Key == EKeys::Right || Key == EKeys::Gamepad_DPad_Right || Key == EKeys::Gamepad_LeftStick_Right ? 1 : -1);
    else if ((Key == EKeys::Enter || Key == EKeys::Gamepad_FaceButton_Bottom) && !Event.IsRepeat())
    {
        if (Selected == Surprise)
            SurpriseMe();
        else if (Selected == Stamp)
            StampIt();
        else if (Selected == Name)
            Select(Model);
        else
            Change(1);
    }
    else if (Key == EKeys::Gamepad_FaceButton_Top && !Event.IsRepeat())
        SurpriseMe();
    else if (Selected == Name)
    {
        if (Key == EKeys::BackSpace && !Draft.Name.IsEmpty())
            Draft.Name.LeftChopInline(1);
        else if (Key == EKeys::Delete)
            Draft.Name.Empty();
        else
            return FReply::Handled();
        Suggestion = INDEX_NONE;
        Show();
    }
    else if (Key == EKeys::R)
        SurpriseMe();
    return FReply::Handled();
}

FReply SRebirthOffice::OnKeyChar(const FGeometry&, const FCharacterEvent& Event)
{
    const TCHAR C = Event.GetCharacter();
    if (IsStamping() || Selected != Name || !HorseLook::IsNameChar(C) || Draft.Name.Len() >= HorseLook::MaxName ||
        (C == ' ' && Draft.Name.IsEmpty()))
        return FReply::Handled();
    Draft.Name.AppendChar(FChar::ToUpper(C));
    Suggestion = INDEX_NONE;
    if (!bTyped)
    {
        bTyped = true;
        Say(TEXT("SPELL IT CAREFULLY. HOOVES ARE CLUMSY."));
    }
    Show();
    return FReply::Handled();
}

float SRebirthOffice::Scale(const FGeometry& Geometry) const
{
    return FMath::Min(Geometry.GetLocalSize().X / 1250.f, Geometry.GetLocalSize().Y / 900.f);
}

int32 SRebirthOffice::Hit(const FGeometry& Geometry, const FPointerEvent& Event) const
{
    using namespace RebirthOffice;
    const float S = Scale(Geometry);
    if (S <= 0)
        return INDEX_NONE;
    const auto P = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()) / S;
    const float Y = P.Y - Top;
    const int32 I = FMath::FloorToInt(Y / Step);
    return P.X >= Left && P.X < Left + Width && I >= 0 && I < Count && Y - I * Step < RowHeight ? I : INDEX_NONE;
}

FReply SRebirthOffice::OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event)
{
    if (IsStamping())
        return FReply::Handled();
    const int32 I = Hit(Geometry, Event);
    const bool bLeft = Event.GetEffectingButton() == EKeys::LeftMouseButton;
    if (I == INDEX_NONE)
    {
        // Drag anywhere beside the form to turn the view.
        if (!bLeft)
            return FReply::Handled();
        bDragging = true;
        return FReply::Handled().CaptureMouse(SharedThis(this));
    }
    Select(static_cast<ERow>(I));
    if (I == Surprise && bLeft)
        SurpriseMe();
    else if (I == Stamp && bLeft)
        StampIt();
    else if (I != Name && I < Surprise)
        Change(bLeft ? 1 : -1);
    return FReply::Handled();
}

FReply SRebirthOffice::OnMouseButtonUp(const FGeometry&, const FPointerEvent&)
{
    if (!bDragging)
        return FReply::Handled();
    bDragging = false;
    return FReply::Handled().ReleaseMouseCapture();
}

FReply SRebirthOffice::OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event)
{
    if (bDragging)
        Turn += Event.GetCursorDelta().X * .3f;
    else if (!IsStamping() && !Event.GetCursorDelta().IsNearlyZero())
        if (const int32 I = Hit(Geometry, Event); I != INDEX_NONE)
            Select(static_cast<ERow>(I));
    return FReply::Handled();
}

FReply SRebirthOffice::OnMouseWheel(const FGeometry& Geometry, const FPointerEvent& Event)
{
    const int32 I = Hit(Geometry, Event);
    if (IsStamping() || I == INDEX_NONE || I == Name || I >= Surprise)
        return FReply::Handled();
    Select(static_cast<ERow>(I));
    Change(Event.GetWheelDelta() > 0 ? 1 : -1);
    return FReply::Handled();
}

FString SRebirthOffice::Value(ERow Row) const
{
    using namespace HorseLook;
    switch (Row)
    {
    case PastLife:
        return PastLives()[Draft.PastLife].Name;
    case Name:
        return Draft.Name;
    case Model:
        return Draft.bClassic ? TEXT("CLASSIC") : TEXT("DIORAMA");
    case Coat:
        return Coats()[Draft.Coat].Name;
    case Mane:
        return Manes()[Draft.Mane].Name;
    case Markings:
        return HorseLook::Markings()[Draft.Markings].Name;
    case Head:
    case Face:
    case Neck:
    case Back:
    {
        const auto Slot = static_cast<EHorseSlot>(Row - Head);
        return Wear(Slot)[Get(Draft, Slot)].Name;
    }
    default:
        return FString();
    }
}

TOptional<FLinearColor> SRebirthOffice::Swatch(ERow Row) const
{
    switch (Row)
    {
    case Coat:
        return HorseLook::Coats()[Draft.Coat].Body;
    case Mane:
        return HorseLook::Manes()[Draft.Mane].Color;
    case Markings:
        return HorseLook::MarkingColor(Draft);
    default:
        return {};
    }
}

int32 SRebirthOffice::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out,
                              int32 Layer, const FWidgetStyle&, bool) const
{
    using namespace RebirthOffice;
    const float S = Scale(G);
    if (S <= 0)
        return Layer;
    const float Wide = G.GetLocalSize().X / S, High = G.GetLocalSize().Y / S;
    auto Geo = [&](float X, float Y, float W, float H)
    { return G.ToPaintGeometry(FVector2f(W * S, H * S), FSlateLayoutTransform(FVector2f(X * S, Y * S))); };
    auto Box = [&](float X, float Y, float W, float H, FLinearColor Color, int32 Above = 1)
    {
        FSlateDrawElement::MakeBox(Out, Layer + Above, Geo(X, Y, W, H), FCoreStyle::Get().GetBrush("WhiteBrush"),
                                   ESlateDrawEffect::None, Color);
    };
    auto Label = [&](float X, float Y, float Size, const FString& Text, FLinearColor Color = FLinearColor::White,
                     int32 Above = 2)
    {
        FSlateDrawElement::MakeText(Out, Layer + Above, Geo(X, Y, 1400, 170), Text, FSlateFontInfo(Font, Size * S),
                                    ESlateDrawEffect::None, Color);
    };

    // The form sits on a dark wash that fades out before it reaches the horse.
    const FLinearColor Wash(.001f, .005f, .004f, .88f);
    FSlateDrawElement::MakeGradient(Out, Layer, Geo(0, 0, 900, High),
                                    {FSlateGradientStop(FVector2f::ZeroVector, Wash),
                                     FSlateGradientStop(FVector2f(560 * S, 0), FLinearColor(.002, .006, .005, .7)),
                                     FSlateGradientStop(FVector2f(900 * S, 0), FLinearColor::Transparent)},
                                    Orient_Vertical);

    Box(57, 52, 15, 15, Lime);
    Label(87, 35, 21, TEXT("FORM H-1     REBIRTH OFFICE"));
    Label(54, 66, 58, TEXT("REINCARNATE"));
    Label(57, 160, 17,
          bFirst ? TEXT("BEFORE YOU RIDE, THE OFFICE NEEDS A FEW DETAILS.")
                 : TEXT("CHANGE ANYTHING. THE OFFICE WILL PRETEND NOT TO NOTICE."),
          Dim);

    for (int32 I = 0; I < Count; ++I)
    {
        const float Y = Top + I * Step;
        const bool bOn = I == Selected;
        const FLinearColor Ink = bOn ? FLinearColor::Black : FLinearColor::White;
        if (bOn)
        {
            Box(Left, Y, Width - 20, RowHeight, Lime);
            for (int32 J = 0; J < 20; ++J)
                Box(Left + Width - 20 + J, Y, 1, RowHeight - 2 * J, Lime);
        }
        if (I >= Surprise)
        {
            Label(75, Y + 4, 23, I == Surprise ? TEXT("SURPRISE ME     [R]") : TEXT("STAMP & RIDE"), Ink);
            continue;
        }
        Label(75, Y + 11, 15, Labels[I], bOn ? FLinearColor::Black : Dim);
        float X = Values;
        if (const TOptional<FLinearColor> Color = Swatch(static_cast<ERow>(I)))
        {
            Box(X, Y + 10, 20, 20, bOn ? FLinearColor::Black : FLinearColor(1, 1, 1, .85f));
            Box(X + 2, Y + 12, 16, 16, *Color, 2);
            X += 32;
        }
        FString Text = Value(static_cast<ERow>(I));
        FLinearColor Shade = Ink;
        if (I == Name)
        {
            if (Text.IsEmpty() && !bOn)
            {
                Text = TEXT("TYPE A NAME");
                Shade = Dim;
            }
            if (bOn && FMath::Fmod(Clock, 1.f) < .6f)
                Text += TEXT("|");
        }
        else if (bOn)
            Text = FString(TEXT("<  ")) + Text + TEXT("  >");
        Label(X, Y + 4, 22, Text, Shade);
    }

    Box(57, 771, 9, 9, Lime);
    Label(76, 761, 15, TEXT("CLERK"), Dim);
    Label(136, 757, 19, Quip, Lime);
    Label(55, 826, 15,
          TEXT("[UP / DOWN]  CHOOSE     [LEFT / RIGHT]  CHANGE     [R]  SURPRISE     [DRAG]  TURN     [ESC]  BACK"),
          Dim);
    Label(55, 851, 15,
          TEXT("[D-PAD]  CHOOSE / CHANGE     [BOTTOM]  SELECT     [RIGHT]  BACK     [TOP]  SURPRISE"), Dim);

    if (StampTime >= 0)
    {
        // A rubber stamp lands over the horse: it starts large and settles.
        const float K = 1 + .7f * (1 - FMath::SmoothStep(0.f, .16f, StampTime));
        const float W = 470 * K, H = 140 * K, Edge = 7 * K;
        const float X = Wide * .7f - W / 2, Y = High * .47f - H / 2;
        const FLinearColor Ink(Lime.R, Lime.G, Lime.B, FMath::Min(1.f, StampTime * 8));
        Box(X, Y, W, Edge, Ink, 3);
        Box(X, Y + H - Edge, W, Edge, Ink, 3);
        Box(X, Y, Edge, H, Ink, 3);
        Box(X + W - Edge, Y, Edge, H, Ink, 3);
        Label(X + 34 * K, Y + 4 * K, 86 * K, TEXT("APPROVED"), Ink, 4);
    }
    return Layer + 4;
}
