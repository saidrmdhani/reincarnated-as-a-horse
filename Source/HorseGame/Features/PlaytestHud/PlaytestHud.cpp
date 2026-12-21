#include "Features/PlaytestHud/PlaytestHud.h"
#include "Components/InputComponent.h"
#include "DynamicRHI.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/HorseStyles/HorseStyles.h"
#include "Features/TrailMenu/TrailMenu.h"
#include "Fonts/CompositeFont.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "Pasture.h"
#include "Rendering/DrawElements.h"
#include "RenderTimer.h"
#include "Styling/CoreStyle.h"
#include "TimerManager.h"
#include "UObject/UnrealType.h"
#include "Widgets/SLeafWidget.h"

namespace PlaytestHud
{
const FLinearColor PlaytestLime(.63f, 1.f, .003f);
const FLinearColor PlaytestAmber(1.f, .55f, .05f);
const FLinearColor PlaytestDim(1, 1, 1, .62f);
const FLinearColor PlaytestPanel(0, .006f, .005f, .78f);
const TCHAR* const PlaytestConfigSection = TEXT("PlaytestHud");

// The player's overlay choice lives for the whole process, so it survives travel between fields.
FOverlays& Choice()
{
    static FOverlays Overlays;
    static bool bLoaded = false;
    if (!bLoaded && GConfig)
    {
        bLoaded = true;
        GConfig->GetBool(PlaytestConfigSection, TEXT("ShowFps"), Overlays.bFps, GGameUserSettingsIni);
        GConfig->GetBool(PlaytestConfigSection, TEXT("ShowPing"), Overlays.bPing, GGameUserSettingsIni);
    }
    return Overlays;
}

TSharedRef<FStandaloneCompositeFont> PlaytestFont()
{
    // The Trail Menu's display face, so the counters sit with the herd chip.
    return MakeShared<FStandaloneCompositeFont>(NAME_None,
                                                FPaths::ProjectContentDir() / TEXT("Features/TrailMenu/Anton.ttf"),
                                                EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
}

// A number property by name, such as the Health meter #94 adds, or a generator's private Seed.
bool PlaytestReadNumber(const UObject* Object, FName Name, double& Out)
{
    if (!Object)
        return false;
    const FNumericProperty* Property = FindFProperty<FNumericProperty>(Object->GetClass(), Name);
    if (!Property || Property->IsEnum())
        return false;
    const void* Value = Property->ContainerPtrToValuePtr<void>(Object);
    Out = Property->IsFloatingPoint() ? Property->GetFloatingPointPropertyValue(Value)
                                      : double(Property->GetSignedIntPropertyValue(Value));
    return true;
}

FString PlaytestNumberText(double Value)
{
    return FMath::IsNearlyEqual(Value, FMath::RoundToDouble(Value)) ? FString::Printf(TEXT("%lld"), int64(Value))
                                                                     : FString::Printf(TEXT("%.1f"), Value);
}

TConstArrayView<FSeedSource> SeedSources()
{
    static const FSeedSource Sources[] = {{TEXT("/Script/HorseGame.GenerationField"), TEXT("FIELD")},
                                          {TEXT("/Script/HorseGame.GroundStreaming"), TEXT("GROUND")},
                                          {TEXT("/Script/HorseGame.PlanetAtlas"), TEXT("PLANET")},
                                          {TEXT("/Script/HorseGame.PlanetGroundSnapshot"), TEXT("PLANET GROUND")}};
    return Sources;
}

FString PlaytestCycles(uint32 Cycles)
{
    return FString::Printf(TEXT("%.1f MS"), FPlatformTime::ToMilliseconds(Cycles));
}
} // namespace PlaytestHud

// The FPS and ping chips in the top-right corner. Hit-test invisible and collapsed when both are off.
class SPlaytestOverlay final : public SLeafWidget
{
  public:
    SLATE_BEGIN_ARGS(SPlaytestOverlay)
    {
    }
    SLATE_END_ARGS()
    void Construct(const FArguments&, UPlaytestHudFeature* Owner)
    {
        Feature = Owner;
        Font = PlaytestHud::PlaytestFont();
        SetVisibility(EVisibility::HitTestInvisible);
    }
    FVector2D ComputeDesiredSize(float) const override
    {
        return FVector2D(1600, 900);
    }
    int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
                  const FWidgetStyle&, bool) const override;

  private:
    TWeakObjectPtr<UPlaytestHudFeature> Feature;
    TSharedPtr<FStandaloneCompositeFont> Font;
};

int32 SPlaytestOverlay::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out,
                                int32 Layer, const FWidgetStyle&, bool) const
{
    using namespace PlaytestHud;
    const UPlaytestHudFeature* Owner = Feature.Get();
    if (!Owner || Owner->OtherMenuOpen())
        return Layer;
    const FOverlays& Show = Owner->Overlays();
    // The same scale as the herd chip, so both read at one size.
    const float S = FMath::Min(G.GetLocalSize().X / 1250.f, G.GetLocalSize().Y / 900.f);
    if (S <= 0 || !Show.Any())
        return Layer;
    const float Wide = G.GetLocalSize().X / S;
    auto Geo = [&](float X, float Y, float W, float H)
    { return G.ToPaintGeometry(FVector2f(W * S, H * S), FSlateLayoutTransform(FVector2f(X * S, Y * S))); };
    const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
    const FSlateFontInfo Info(Font, 20);
    auto Width = [&](const FString& Value) { return float(Measure->Measure(Value, Info).X); };

    // A new host's gate chip takes the corner for a few seconds; sit below it meanwhile.
    float Y = 30;
    if (const auto* Trail = Owner->GetWorld()->GetSubsystem<UTrailMenuFeature>();
        Trail && FPlatformTime::Seconds() < Trail->ChipUntil())
        Y += 56;
    float Right = Wide - 40;
    // Right to left: ping sits outermost, FPS beside it. Each chip keeps a fixed minimum width so
    // the numbers never make it jitter.
    auto Chip = [&](const FString& Name, const FString& Value, const FString& Widest, FLinearColor Ink)
    {
        const float W = 22 + Width(Name) + 12 + FMath::Max(Width(Value), Width(Widest)) + 22;
        const float X = Right - W;
        FSlateDrawElement::MakeBox(Out, Layer, Geo(X, Y, W, 42), FCoreStyle::Get().GetBrush("WhiteBrush"),
                                   ESlateDrawEffect::None, PlaytestPanel);
        FSlateDrawElement::MakeText(Out, Layer + 1, Geo(X + 22, Y + 3, 400, 60), Name, FSlateFontInfo(Font, 20 * S),
                                    ESlateDrawEffect::None, PlaytestDim);
        FSlateDrawElement::MakeText(Out, Layer + 1, Geo(X + 22 + Width(Name) + 12, Y + 3, 400, 60), Value,
                                    FSlateFontInfo(Font, 20 * S), ESlateDrawEffect::None, Ink);
        Right = X - 10;
    };
    if (Show.bPing)
    {
        const FPing Ping = Owner->Ping();
        Chip(TEXT("PING"), PingValue(Ping), TEXT("000 MS"), PingAvailable(Ping) ? FLinearColor::White : PlaytestDim);
    }
    if (Show.bFps)
    {
        const FFrameMeter& Frames = Owner->Frames();
        const FLinearColor Ink = !Frames.bValid ? PlaytestDim : Frames.Fps < FpsFloor ? PlaytestAmber : FLinearColor::White;
        Chip(TEXT("FPS"), FpsValue(Frames), TEXT("000"), Ink);
    }
    return Layer + 1;
}

// The F6 debug menu: four read-only sections and the overlay switches.
class SPlaytestMenu final : public SLeafWidget
{
  public:
    SLATE_BEGIN_ARGS(SPlaytestMenu)
    {
    }
    SLATE_END_ARGS()
    void Construct(const FArguments&, UPlaytestHudFeature* Owner)
    {
        Feature = Owner;
        Font = PlaytestHud::PlaytestFont();
    }
    bool SupportsKeyboardFocus() const override
    {
        return true;
    }
    FVector2D ComputeDesiredSize(float) const override
    {
        return FVector2D(1600, 900);
    }
    FReply OnKeyDown(const FGeometry&, const FKeyEvent& Event) override
    {
        const FKey Key = Event.GetKey();
        UPlaytestHudFeature* Owner = Feature.Get();
        if (!Owner)
            return FReply::Unhandled();
        // Let the developer console through.
        if (Key == EKeys::Tilde)
            return FReply::Unhandled();
        if (Event.IsRepeat())
            return FReply::Handled();
        if (Key == EKeys::F6 || Key == EKeys::Escape)
            Owner->CloseMenu();
        else if (Key == EKeys::F)
            Activate(0);
        else if (Key == EKeys::P)
            Activate(1);
        else if (Key == EKeys::X)
            Activate(2);
        else if (Key == EKeys::Up || Key == EKeys::Down)
            Selected = (Selected + (Key == EKeys::Down ? 1 : Controls - 1)) % Controls;
        else if (Key == EKeys::Enter || Key == EKeys::SpaceBar)
            Activate(Selected);
        // Every other key stays here, so riding and the Trail Menu keys wait until the menu closes.
        return FReply::Handled();
    }
    FReply OnMouseMove(const FGeometry& G, const FPointerEvent& E) override
    {
        const int32 I = Hit(G, E);
        if (I != INDEX_NONE && !E.GetCursorDelta().IsNearlyZero())
            Selected = I;
        return FReply::Handled();
    }
    FReply OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E) override
    {
        const int32 I = Hit(G, E);
        if (I != INDEX_NONE && E.GetEffectingButton() == EKeys::LeftMouseButton)
        {
            Selected = I;
            Activate(I);
        }
        return FReply::Handled();
    }
    int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
                  const FWidgetStyle&, bool) const override;

  private:
    static constexpr int32 Controls = 3;
    static float Scale(const FGeometry& G)
    {
        return FMath::Min(G.GetLocalSize().X / 1600.f, G.GetLocalSize().Y / 900.f);
    }
    void Activate(int32 Control)
    {
        UPlaytestHudFeature* Owner = Feature.Get();
        if (!Owner)
            return;
        PlaytestHud::FOverlays Next = Owner->Overlays();
        if (Control == 0)
            Next.bFps = !Next.bFps;
        else if (Control == 1)
            Next.bPing = !Next.bPing;
        else
            Next = {};
        Owner->SetOverlays(Next);
    }
    int32 Hit(const FGeometry& G, const FPointerEvent& E) const
    {
        const float S = Scale(G);
        if (S <= 0)
            return INDEX_NONE;
        const FVector2f P = FVector2f(G.AbsoluteToLocal(E.GetScreenSpacePosition()) / S);
        for (int32 I = 0; I < Hits.Num(); ++I)
            if (Hits[I].IsInside(P))
                return I;
        return INDEX_NONE;
    }

    TWeakObjectPtr<UPlaytestHudFeature> Feature;
    TSharedPtr<FStandaloneCompositeFont> Font;
    int32 Selected = 0;
    // Where the overlay switches were drawn, in layout units, for the mouse.
    mutable TArray<FBox2f> Hits;
};

int32 SPlaytestMenu::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out,
                             int32 Layer, const FWidgetStyle&, bool) const
{
    using namespace PlaytestHud;
    const UPlaytestHudFeature* Owner = Feature.Get();
    const float S = Scale(G);
    if (!Owner || S <= 0)
        return Layer;
    auto Geo = [&](float X, float Y, float W, float H)
    { return G.ToPaintGeometry(FVector2f(W * S, H * S), FSlateLayoutTransform(FVector2f(X * S, Y * S))); };
    auto Box = [&](float X, float Y, float W, float H, FLinearColor Color, int32 Above = 0)
    {
        FSlateDrawElement::MakeBox(Out, Layer + Above, Geo(X, Y, W, H), FCoreStyle::Get().GetBrush("WhiteBrush"),
                                   ESlateDrawEffect::None, Color);
    };
    const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
    auto Display = [&](float Size) { return FSlateFontInfo(Font, Size); };
    auto Plain = [](float Size) { return FCoreStyle::GetDefaultFontStyle("Bold", Size); };
    auto Text = [&](float X, float Y, const FSlateFontInfo& Info, const FString& Value, FLinearColor Color)
    {
        FSlateFontInfo Scaled = Info;
        Scaled.Size = Info.Size * S;
        FSlateDrawElement::MakeText(Out, Layer + 2, Geo(X, Y, 900, 80), Value, Scaled, ESlateDrawEffect::None, Color);
    };
    auto Width = [&](const FSlateFontInfo& Info, const FString& Value) { return float(Measure->Measure(Value, Info).X); };

    // Below the herd chip in the top-left corner, and narrow enough to leave the horse in view.
    constexpr float Left = 36, Top = 84, PanelW = 776;
    constexpr float ColW = 350, LabelW = 118, RowH = 24, LineH = 20;
    const float ColX[2] = {Left + 24, Left + 24 + ColW + 28};
    const FSlateFontInfo LabelFont = Plain(11), ValueFont = Plain(13), HeadFont = Display(19);
    const float ValueW = ColW - LabelW;

    // Lay out both columns first so the panel can fit them.
    const FSnapshot& Snap = Owner->Snapshot();
    const TCHAR* Columns[2][2] = {{Names::Performance, Names::Network}, {Names::Character, Names::World}};
    struct FLine
    {
        float X, Y;
        FString Text;
        bool bLabel, bAvailable;
    };
    TArray<FLine> Lines;
    struct FHead
    {
        FVector2f At;
        FString Title;
    };
    TArray<FHead> Heads;
    float ColumnEnd[2] = {0, 0};
    const float FirstY = Top + 92;
    for (int32 C = 0; C < 2; ++C)
    {
        float Y = FirstY;
        for (const TCHAR* Title : Columns[C])
        {
            const FSection* Found = Snap.Sections.FindByPredicate([&](const FSection& Sec) { return Sec.Title == Title; });
            Heads.Add({FVector2f(ColX[C], Y), Title});
            Y += 34;
            if (Found)
                for (const FRow& Row : Found->Rows)
                {
                    Lines.Add({ColX[C], Y + 2, Row.Label, true, true});
                    TArray<FString> Words;
                    Row.Value.ParseIntoArray(Words, TEXT(", "));
                    const TArray<FString> Wrapped =
                        Words.Num() > 1 ? Wrap(Words, TEXT(", "), ValueW, [&](const FString& V) { return Width(ValueFont, V); })
                                        : TArray<FString>{Row.Value};
                    for (int32 L = 0; L < Wrapped.Num(); ++L)
                        Lines.Add({ColX[C] + LabelW, Y + L * LineH, Wrapped[L], false, Row.bAvailable});
                    Y += RowH + (Wrapped.Num() - 1) * LineH;
                }
            Y += 16;
        }
        ColumnEnd[C] = Y;
    }

    // The overlay switches close the left column.
    float Y = ColumnEnd[0];
    Heads.Add({FVector2f(ColX[0], Y), TEXT("OVERLAYS")});
    Y += 34;
    const FOverlays& Show = Owner->Overlays();
    struct FControl
    {
        const TCHAR* Key;
        const TCHAR* Name;
        int32 State; // 1 on, 0 off, -1 an action
    };
    const FControl Switches[Controls] = {{TEXT("F"), TEXT("FPS COUNTER"), Show.bFps ? 1 : 0},
                                         {TEXT("P"), TEXT("PING"), Show.bPing ? 1 : 0},
                                         {TEXT("X"), TEXT("HIDE ALL OVERLAYS"), -1}};
    Hits.Reset();
    const float SwitchY = Y;
    for (int32 I = 0; I < Controls; ++I)
        Hits.Add(FBox2f(FVector2f(ColX[0] - 8, SwitchY + I * 38), FVector2f(ColX[0] + ColW, SwitchY + I * 38 + 32)));
    ColumnEnd[0] = SwitchY + Controls * 38 + 8;

    const float PanelH = FMath::Min(FMath::Max(ColumnEnd[0], ColumnEnd[1]) - Top + 20, 900.f - Top - 20);
    Box(Left, Top, PanelW, PanelH, FLinearColor(.001f, .005f, .004f, .88f));
    Box(Left, Top, 6, PanelH, PlaytestLime, 1);
    Text(ColX[0], Top + 12, Display(30), TEXT("PLAYTEST DEBUG"), PlaytestLime);
    Text(ColX[0], Top + 60, Plain(11),
         TEXT("[F6] OR [ESC] CLOSE     [F] FPS     [P] PING     [X] HIDE ALL     NOTHING HERE CHANGES THE GAME"), PlaytestDim);
    for (const auto& Head : Heads)
    {
        Text(Head.At.X, Head.At.Y, HeadFont, Head.Title, PlaytestLime);
        Box(Head.At.X, Head.At.Y + 30, ColW, 1, FLinearColor(1, 1, 1, .18f), 1);
    }
    for (const FLine& L : Lines)
        Text(L.X, L.Y, L.bLabel ? LabelFont : ValueFont, L.Text,
             L.bLabel ? PlaytestDim : L.bAvailable ? FLinearColor::White : FLinearColor(1, 1, 1, .45f));
    for (int32 I = 0; I < Controls; ++I)
    {
        const float RY = SwitchY + I * 38;
        const bool bOn = I == Selected;
        const FLinearColor Ink = bOn ? FLinearColor::Black : FLinearColor::White;
        if (bOn)
            Box(ColX[0] - 8, RY, ColW + 8, 32, PlaytestLime, 1);
        Text(ColX[0], RY + 6, ValueFont, FString::Printf(TEXT("[%s]"), Switches[I].Key), bOn ? Ink : PlaytestDim);
        Text(ColX[0] + 40, RY + 6, ValueFont, Switches[I].Name, Ink);
        if (Switches[I].State >= 0)
        {
            const FString Pill = Switches[I].State ? TEXT("ON") : TEXT("OFF");
            const float W = 48;
            const float X = ColX[0] + ColW - W - 8;
            Box(X, RY + 5, W, 22, Switches[I].State ? (bOn ? FLinearColor::Black : PlaytestLime) : FLinearColor(1, 1, 1, .2f),
                1);
            Text(X + (W - Width(ValueFont, Pill)) / 2, RY + 6, ValueFont, Pill,
                 Switches[I].State ? (bOn ? PlaytestLime : FLinearColor::Black) : FLinearColor::White);
        }
    }
    return Layer + 2;
}

UPlaytestHudFeature::UPlaytestHudFeature()
{
    bEnabledByDefault = true;
}

void UPlaytestHudFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_DedicatedServer)
        return;
    if (FApp::CanEverRender())
        World.GetTimerManager().SetTimer(AttachTimer, this, &UPlaytestHudFeature::Attach, .1f, true);
    UpdateTimer();
}

void UPlaytestHudFeature::Deinitialize()
{
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(AttachTimer);
        World->GetTimerManager().ClearTimer(RefreshTimer);
    }
    // Travel with the menu open: hand the next world riding input, as closing the menu would.
    if (Menu && Player.IsValid())
    {
        Player->SetShowMouseCursor(false);
        Player->SetInputMode(FInputModeGameOnly());
    }
    if (UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr)
    {
        if (Menu)
            Viewport->RemoveViewportWidgetContent(Menu.ToSharedRef());
        if (Overlay)
            Viewport->RemoveViewportWidgetContent(Overlay.ToSharedRef());
    }
    Menu.Reset();
    Overlay.Reset();
    Super::Deinitialize();
}

void UPlaytestHudFeature::Attach()
{
    UWorld* World = GetWorld();
    auto* PC = World->GetFirstPlayerController();
    // Wait for the horse, as the Trail Menu does, so its attach cannot reset input under an open menu.
    if (!PC || !PC->IsLocalController() || !PC->GetPawn() || !PC->InputComponent || !World->GetGameViewport())
        return;
    World->GetTimerManager().ClearTimer(AttachTimer);
    Player = PC;
    PC->InputComponent->BindKey(EKeys::F6, IE_Pressed, this, &UPlaytestHudFeature::ToggleMenu);
    Overlay = SNew(SPlaytestOverlay, this);
    World->GetGameViewport()->AddViewportWidgetContent(Overlay.ToSharedRef(), 60);
    UpdateOverlay();
}

const PlaytestHud::FOverlays& UPlaytestHudFeature::Overlays() const
{
    return PlaytestHud::Choice();
}

void UPlaytestHudFeature::SetOverlays(const PlaytestHud::FOverlays& Choice, bool bRemember)
{
    PlaytestHud::Choice() = Choice;
    if (bRemember && GConfig)
    {
        GConfig->SetBool(PlaytestHud::PlaytestConfigSection, TEXT("ShowFps"), Choice.bFps, GGameUserSettingsIni);
        GConfig->SetBool(PlaytestHud::PlaytestConfigSection, TEXT("ShowPing"), Choice.bPing, GGameUserSettingsIni);
        GConfig->Flush(false, GGameUserSettingsIni);
    }
    UE_LOG(LogTemp, Display, TEXT("PlaytestHud overlays fps=%d ping=%d"), Choice.bFps, Choice.bPing);
    UpdateOverlay();
    UpdateTimer();
}

void UPlaytestHudFeature::Watch(bool bOn)
{
    bWatch = bOn;
    UpdateTimer();
}

bool UPlaytestHudFeature::IsRefreshing() const
{
    return GetWorld() && GetWorld()->GetTimerManager().IsTimerActive(RefreshTimer);
}

void UPlaytestHudFeature::UpdateOverlay()
{
    if (Overlay)
        Overlay->SetVisibility(Overlays().Any() ? EVisibility::HitTestInvisible : EVisibility::Collapsed);
}

// Nothing ticks while nothing shows: the counter costs one timer at 4 Hz only when it is on.
void UPlaytestHudFeature::UpdateTimer()
{
    UWorld* World = GetWorld();
    if (!World || World->GetNetMode() == NM_DedicatedServer)
        return;
    FTimerManager& Timers = World->GetTimerManager();
    const bool bNeed = Overlays().Any() || Menu.IsValid() || bWatch;
    if (bNeed && !Timers.IsTimerActive(RefreshTimer))
    {
        Meter.Reset();
        Timers.SetTimer(RefreshTimer, this, &UPlaytestHudFeature::Refresh, .25f, true);
        Refresh();
    }
    else if (!bNeed && Timers.IsTimerActive(RefreshTimer))
    {
        Timers.ClearTimer(RefreshTimer);
        Meter.Reset();
        LastPing = {};
    }
}

void UPlaytestHudFeature::Refresh()
{
    Meter.Sample(GFrameCounter, FPlatformTime::Seconds());
    const UWorld* World = GetWorld();
    const APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
    const APlayerState* PS = PC ? PC->PlayerState : nullptr;
    const UNetDriver* Driver = World ? World->GetNetDriver() : nullptr;
    const UNetConnection* Server = Driver ? Driver->ServerConnection : nullptr;
    LastPing = PlaytestHud::ReadPing(Role(), Link(), PS ? PS->GetPingInMilliseconds() : 0.f, Server ? Server->AvgLag : 0.f);
    // The Trail Menu or the office opened on top, for example from Escape in the same frame as F6.
    // Give them the screen; CloseMenu leaves their input mode alone.
    if (Menu && OtherMenuOpen())
        CloseMenu();
    if (Menu)
        Shown = BuildSnapshot();
}

PlaytestHud::ERole UPlaytestHudFeature::Role() const
{
    switch (GetWorld() ? GetWorld()->GetNetMode() : NM_Standalone)
    {
    case NM_Client:
        return PlaytestHud::ERole::Client;
    case NM_ListenServer:
        return PlaytestHud::ERole::Host;
    case NM_DedicatedServer:
        return PlaytestHud::ERole::Server;
    default:
        return PlaytestHud::ERole::Offline;
    }
}

PlaytestHud::ELink UPlaytestHudFeature::Link() const
{
    if (Role() != PlaytestHud::ERole::Client)
        return PlaytestHud::ELink::None;
    const UNetDriver* Driver = GetWorld()->GetNetDriver();
    const UNetConnection* Server = Driver ? Driver->ServerConnection : nullptr;
    if (!Server)
        return PlaytestHud::ELink::None;
    switch (Server->GetConnectionState())
    {
    case USOCK_Open:
        return PlaytestHud::ELink::Open;
    case USOCK_Pending:
        return PlaytestHud::ELink::Connecting;
    default:
        return PlaytestHud::ELink::Closed;
    }
}

bool UPlaytestHudFeature::OtherMenuOpen() const
{
    const UWorld* World = GetWorld();
    if (!World)
        return false;
    const auto* Trail = World->GetSubsystem<UTrailMenuFeature>();
    const auto* Styles = World->GetSubsystem<UHorseStylesFeature>();
    return (Trail && Trail->IsMenuOpen()) || (Styles && Styles->IsOfficeOpen());
}

void UPlaytestHudFeature::ToggleMenu()
{
    if (Menu)
    {
        CloseMenu();
        return;
    }
    UWorld* World = GetWorld();
    if (!Player.IsValid() || !World || !World->GetGameViewport() || OtherMenuOpen())
        return;
    Menu = SNew(SPlaytestMenu, this);
    Shown = BuildSnapshot();
    World->GetGameViewport()->AddViewportWidgetContent(Menu.ToSharedRef(), 110);
    // The horse stops where it is; the server and everyone else carry on.
    Player->FlushPressedKeys();
    Player->SetShowMouseCursor(true);
    Player->SetInputMode(FInputModeUIOnly().SetWidgetToFocus(Menu).SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock));
    UE_LOG(LogTemp, Display, TEXT("PlaytestHud menu opened"));
    UpdateTimer();
}

void UPlaytestHudFeature::CloseMenu()
{
    if (!Menu)
        return;
    if (UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr)
        Viewport->RemoveViewportWidgetContent(Menu.ToSharedRef());
    Menu.Reset();
    if (Player.IsValid() && !OtherMenuOpen())
    {
        Player->SetShowMouseCursor(false);
        Player->SetInputMode(FInputModeGameOnly());
    }
    UE_LOG(LogTemp, Display, TEXT("PlaytestHud menu closed"));
    UpdateTimer();
}

PlaytestHud::FSnapshot UPlaytestHudFeature::BuildSnapshot() const
{
    using namespace PlaytestHud;
    FSnapshot Snap;
    UWorld* World = GetWorld();
    if (!World)
        return Snap;
    const AGameStateBase* State = World->GetGameState();
    const APlayerController* PC = World->GetFirstPlayerController();
    const APlayerState* PS = PC ? PC->PlayerState : nullptr;
    const auto* Horse = PC ? Cast<AHorseRunner>(PC->GetPawn()) : nullptr;
    const FString None = TEXT("UNAVAILABLE");

    {
        FSection& Perf = Snap.Sections.Add_GetRef({Names::Performance});
        Perf.Rows.Add({TEXT("FPS"), FpsValue(Meter), Meter.bValid});
        Perf.Rows.Add({TEXT("FRAME TIME"), FrameMsValue(Meter), Meter.bValid});
        const float Cap = GEngine ? GEngine->GetMaxFPS() : 0.f;
        Perf.Rows.Add({TEXT("FRAME CAP"), Cap > 0 ? FString::Printf(TEXT("%.0f FPS"), Cap) : FString(TEXT("NONE"))});
        Perf.Rows.Add({TEXT("GAME THREAD"), PlaytestCycles(GGameThreadTime), GGameThreadTime > 0});
        Perf.Rows.Add({TEXT("RENDER THREAD"), GRenderThreadTime ? PlaytestCycles(GRenderThreadTime) : None,
                       GRenderThreadTime > 0});
        const uint32 Gpu = FApp::CanEverRender() ? RHIGetGPUFrameCycles(0) : 0;
        Perf.Rows.Add({TEXT("GPU"), Gpu ? PlaytestCycles(Gpu) : None, Gpu > 0});
    }
    {
        FSection& Net = Snap.Sections.Add_GetRef({Names::Network});
        const ERole R = Role();
        const ELink L = Link();
        Net.Rows.Add({TEXT("STATUS"), LinkValue(R, L), R != ERole::Client || L == ELink::Open});
        Net.Rows.Add({TEXT("ROLE"), RoleValue(R)});
        Net.Rows.Add({TEXT("PLAYERS"), State ? FString::FromInt(State->PlayerArray.Num()) : None, State != nullptr});
        Net.Rows.Add({TEXT("PING"), PingValue(LastPing), PingAvailable(LastPing)});
        UNetDriver* Driver = World->GetNetDriver();
        UNetConnection* Server = Driver ? Driver->ServerConnection.Get() : nullptr;
        if (R == ERole::Client)
            Net.Rows.Add({TEXT("SERVER"), Server ? Server->LowLevelGetRemoteAddress(true) : None, Server != nullptr});
        else if (R == ERole::Host)
            Net.Rows.Add({TEXT("SERVER"), FString::Printf(TEXT("THIS MACHINE, PORT %d"), World->URL.Port)});
        else
            Net.Rows.Add({TEXT("SERVER"), TEXT("NONE"), false});
    }
    {
        FSection& Who = Snap.Sections.Add_GetRef({Names::Character});
        Who.Rows.Add({TEXT("PLAYER"), PS ? FString::Printf(TEXT("%s  #%d  (YOU)"), *PS->GetPlayerName(), PS->GetPlayerId()) : None,
                      PS != nullptr});
        if (Horse)
        {
            const auto* Movement = Horse->GetCharacterMovement();
            const UEnum* Gaits = StaticEnum<EHorseGait>();
            Who.Rows.Add({TEXT("POSITION"), PositionValue(Horse->GetActorLocation())});
            Who.Rows.Add({TEXT("SPEED"), SpeedValue(Horse->GetVelocity().Size2D())});
            Who.Rows.Add({TEXT("GAIT"), Gaits->GetNameStringByValue(int64(Horse->Gait)).ToUpper()});
            Who.Rows.Add({TEXT("FOOTING"), !Movement             ? None
                                           : Movement->IsFalling() ? FString(TEXT("AIRBORNE"))
                                           : Movement->IsMovingOnGround() ? FString(TEXT("GROUNDED"))
                                                                          : FString(TEXT("OTHER")),
                          Movement != nullptr});
        }
        else
            for (const TCHAR* Label : {TEXT("POSITION"), TEXT("SPEED"), TEXT("GAIT"), TEXT("FOOTING")})
                Who.Rows.Add({Label, TEXT("NO HORSE"), false});
        // Health and Happiness (#94) are read, never written: from the horse, its components or the
        // player state, whichever carries them.
        for (const TCHAR* Stat : {TEXT("Health"), TEXT("Happiness")})
        {
            double Value = 0;
            bool bFound = PlaytestReadNumber(Horse, Stat, Value) || PlaytestReadNumber(PS, Stat, Value);
            if (!bFound && Horse)
                for (const UActorComponent* Part : Horse->GetComponents())
                    if ((bFound = PlaytestReadNumber(Part, Stat, Value)))
                        break;
            // A negative value is a meter that has not replicated yet.
            Who.Rows.Add({FString(Stat).ToUpper(),
                          !bFound ? FString(TEXT("NOT IN THIS BUILD")) : Value < 0 ? FString(TEXT("WAITING")) : PlaytestNumberText(Value),
                          bFound && Value >= 0});
        }
    }
    {
        FSection& Place = Snap.Sections.Add_GetRef({Names::World});
        const FString Map = UWorld::RemovePIEPrefix(World->GetMapName());
        FString Named = Map;
        for (const TrailMenu::FPlace& P : TrailMenu::Places())
            if (FPackageName::GetShortName(P.Map) == Map)
                Named = FString::Printf(TEXT("%s  (%s)"), P.Name, *Map);
        Place.Rows.Add({TEXT("MAP"), Named.ToUpper()});
        const auto* Trail = World->GetSubsystem<UTrailMenuFeature>();
        const bool bField = Trail && Trail->InField();
        Place.Rows.Add({TEXT("FIELD"), bField ? Trail->FieldName() : FString(TEXT("NOT IN A FIELD")), bField});
        Place.Rows.Add({TEXT("SESSION TIME"), State ? ClockValue(State->GetServerWorldTimeSeconds()) : None, State != nullptr});
        TArray<FString> Features;
        World->ForEachSubsystem<UPastureFeature>([&Features](UPastureFeature* Feature) { Features.Add(Feature->FeatureName()); });
        Features.Sort();
        Place.Rows.Add({TEXT("FEATURES"), FString::Join(Features, TEXT(", ")), Features.Num() > 0});
        // Generators replicate their seed; read whichever this session runs.
        TArray<FString> Seeds;
        for (const FSeedSource& Source : SeedSources())
            if (UClass* Class = FindObject<UClass>(nullptr, Source.Class))
                if (TActorIterator<AActor> It(World, Class); It)
                {
                    double Seed = 0;
                    if (PlaytestReadNumber(*It, TEXT("Seed"), Seed))
                        Seeds.Add(FString::Printf(TEXT("%s %s"), Source.Label, *PlaytestNumberText(Seed)));
                }
        Place.Rows.Add({TEXT("WORLD SEED"), Seeds.Num() ? FString::Join(Seeds, TEXT(", ")) : FString(TEXT("NO GENERATED WORLD")),
                        Seeds.Num() > 0});
    }
    return Snap;
}
