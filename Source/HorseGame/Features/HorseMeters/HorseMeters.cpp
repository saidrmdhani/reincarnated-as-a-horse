#include "Features/HorseMeters/HorseMeters.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "TimerManager.h"
#include "Widgets/SLeafWidget.h"

UHorseMeters::UHorseMeters()
{
    SetIsReplicatedByDefault(true);
}

void UHorseMeters::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UHorseMeters, Health, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UHorseMeters, Happiness, COND_OwnerOnly);
}

UHorseMeters* UHorseMeters::Find(const AActor* Horse)
{
    return Horse ? Horse->FindComponentByClass<UHorseMeters>() : nullptr;
}

int32 UHorseMeters::Get(horsemeters::Meter Which) const
{
    return Which == horsemeters::Meter::Health ? Health : Happiness;
}

bool UHorseMeters::IsKnown() const
{
    return Health != horsemeters::kUnknown && Happiness != horsemeters::kUnknown;
}

bool UHorseMeters::CanWrite() const
{
    const AActor* Owner = GetOwner();
    return !Owner || Owner->HasAuthority();
}

void UHorseMeters::StartLevels()
{
    SetLevel(horsemeters::Meter::Health, horsemeters::kStartHealth);
    SetLevel(horsemeters::Meter::Happiness, horsemeters::kStartHappiness);
}

bool UHorseMeters::SetLevel(horsemeters::Meter Which, int32 Value)
{
    if (!CanWrite())
        return false;
    int32& Level = Which == horsemeters::Meter::Health ? Health : Happiness;
    Level = horsemeters::clampLevel(Value);
    if (AActor* Owner = GetOwner())
        Owner->ForceNetUpdate();
    return true;
}

// Two labelled bars in the bottom-left corner for the local player's own horse. The trail menu's
// notices use the top-left and the horse and trail stay in the middle.
class SHorseMetersHud final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SHorseMetersHud)
    {
    }
    SLATE_END_ARGS()

    void Construct(const FArguments&, UWorld* InWorld)
    {
        World = InWorld;
        SetVisibility(EVisibility::HitTestInvisible);
    }

    FVector2D ComputeDesiredSize(float) const override
    {
        return FVector2D(1600, 900);
    }

    int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
                  const FWidgetStyle&, bool) const override
    {
        const UHorseMeters* Meters = LocalMeters();
        if (!Meters || !Meters->IsKnown())
            return Layer;
        // Lay out on a 1250 x 900 page, the same scale as the trail menu's HUD.
        const float S = FMath::Min(G.GetLocalSize().X / 1250.f, G.GetLocalSize().Y / 900.f);
        if (S <= 0)
            return Layer;
        const float Tall = G.GetLocalSize().Y / S;
        auto Geo = [&](float X, float Y, float W, float H)
        { return G.ToPaintGeometry(FVector2f(W * S, H * S), FSlateLayoutTransform(FVector2f(X * S, Y * S))); };
        auto Box = [&](float X, float Y, float W, float H, const FLinearColor& Color)
        {
            FSlateDrawElement::MakeBox(Out, Layer, Geo(X, Y, W, H), FCoreStyle::Get().GetBrush("WhiteBrush"),
                                       ESlateDrawEffect::None, Color);
        };
        const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle("Bold", FMath::Max(1, FMath::RoundToInt(15 * S)));
        const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
        auto Label = [&](float X, float Y, const FString& Text, const FLinearColor& Color)
        {
            FSlateDrawElement::MakeText(Out, Layer + 1, Geo(X, Y, 400, 30), Text, Font, ESlateDrawEffect::None, Color);
        };

        constexpr float Left = 40, Pad = 16, BarW = 230, BarH = 12, Row = 44;
        const float Top = Tall - 40 - (2 * Row + Pad);
        Box(Left, Top, BarW + 2 * Pad, 2 * Row + Pad, FLinearColor(0, .006f, .005f, .72f));

        int32 Index = 0;
        for (const horsemeters::Meter Which : {horsemeters::Meter::Health, horsemeters::Meter::Happiness})
        {
            const int32 Value = Meters->Get(Which);
            const FLinearColor Tint = Which == horsemeters::Meter::Health ? FLinearColor(.86f, .13f, .08f)
                                                                         : FLinearColor(1.f, .62f, .03f);
            const float Y = Top + Pad + Index++ * Row;
            Label(Left + Pad, Y - 4, ANSI_TO_TCHAR(horsemeters::label(Which)), FLinearColor::White);
            const FString Number = FString::FromInt(Value);
            const float NumberW = Measure->Measure(Number, Font).X / S;
            Label(Left + Pad + BarW - NumberW, Y - 4, Number, FLinearColor(1, 1, 1, .85f));
            Box(Left + Pad, Y + 20, BarW, BarH, FLinearColor(1, 1, 1, .16f));
            Box(Left + Pad, Y + 20, BarW * horsemeters::fill(Value), BarH, Tint);
        }

        // One line per change, so a rendered run's log shows what the player was shown.
        if (ShownHealth != Meters->GetHealth() || ShownHappiness != Meters->GetHappiness())
        {
            ShownHealth = Meters->GetHealth();
            ShownHappiness = Meters->GetHappiness();
            UE_LOG(LogTemp, Display, TEXT("HorseMeters HUD shows Health %d Happiness %d"), ShownHealth, ShownHappiness);
        }
        return Layer + 1;
    }

private:
    const UHorseMeters* LocalMeters() const
    {
        UWorld* W = World.Get();
        const UGameInstance* Game = W ? W->GetGameInstance() : nullptr;
        const APlayerController* PC = Game ? Game->GetFirstLocalPlayerController(W) : nullptr;
        const APawn* Horse = PC ? PC->GetPawn() : nullptr;
        // A menu shows the cursor, and a title or office camera takes the view, sometimes through a
        // blend that has not finished yet. Keep the corner clear for all of them.
        if (!Horse || PC->bShowMouseCursor || PC->GetViewTarget() != Horse)
            return nullptr;
        if (PC->PlayerCameraManager && PC->PlayerCameraManager->PendingViewTarget.Target)
            return nullptr;
        return UHorseMeters::Find(Horse);
    }

    TWeakObjectPtr<UWorld> World;
    mutable int32 ShownHealth = horsemeters::kUnknown;
    mutable int32 ShownHappiness = horsemeters::kUnknown;
};

UHorseMetersFeature::UHorseMetersFeature()
{
    bEnabledByDefault = true;
}

void UHorseMetersFeature::HorseReady(AHorseRunner& Horse)
{
    if (UHorseMeters* Meters = AddReplicatedComponent<UHorseMeters>(Horse))
        Meters->StartLevels();
}

void UHorseMetersFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_DedicatedServer || !FApp::CanEverRender())
        return;
    World.GetTimerManager().SetTimer(AttachTimer, this, &UHorseMetersFeature::AttachHud, .2f, true);
}

void UHorseMetersFeature::AttachHud()
{
    UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
    if (!Viewport)
        return;
    GetWorld()->GetTimerManager().ClearTimer(AttachTimer);
    Hud = SNew(SHorseMetersHud, GetWorld());
    HudViewport = Viewport;
    // Under the trail menu (50 and 100) and the rebirth office (200).
    Viewport->AddViewportWidgetContent(Hud.ToSharedRef(), 40);
}

void UHorseMetersFeature::Deinitialize()
{
    // The viewport outlives the world, so remove the widget through the viewport it was added to.
    if (UGameViewportClient* Viewport = HudViewport.Get(); Viewport && Hud)
        Viewport->RemoveViewportWidgetContent(Hud.ToSharedRef());
    Hud.Reset();
    HudViewport.Reset();
    Super::Deinitialize();
}
