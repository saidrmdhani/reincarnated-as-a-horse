#include "Features/WorldBrowser/WorldBrowserWidgets.h"

#include "Engine/World.h"
#include "Features/WorldBrowser/WorldBrowserActor.h"
#include "Fonts/CompositeFont.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SLeafWidget.h"

namespace
{
FLinearColor WorldBrowserColour(worldbrowser::Rgb C, float Alpha = 1)
{
    return FLinearColor(FColor(C.r, C.g, C.b, uint8(FMath::Clamp(Alpha, 0.f, 1.f) * 255)));
}

FString WorldBrowserText(const std::string& S) { return UTF8_TO_TCHAR(S.c_str()); }

TSharedPtr<const FCompositeFont> WorldBrowserFont()
{
    // The TrailMenu's Anton, so the browser reads as part of the same menu.
    static TSharedPtr<const FCompositeFont> Font = MakeShared<FStandaloneCompositeFont>(
        NAME_None, FPaths::ProjectContentDir() / TEXT("Features/TrailMenu/Anton.ttf"), EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
    return Font;
}

// Draws a sign's silhouette centred at (X, Y) in pixels. Angle turns the wind arrow (degrees,
// clockwise from screen up).
void WorldBrowserSign(FSlateWindowElementList& Out, int32 Layer, const FGeometry& G, worldbrowser::Shape Shape, float X, float Y, float R,
                      double Angle, FLinearColor Colour, float Thick)
{
    auto Lines = [&](TArray<FVector2f> Points) {
        FSlateDrawElement::MakeLines(Out, Layer, G.ToPaintGeometry(), MoveTemp(Points), ESlateDrawEffect::None, Colour, true, Thick);
    };
    auto Ring = [&](int32 Sides, float Radius, float Turn) {
        TArray<FVector2f> P;
        for (int32 I = 0; I <= Sides; ++I)
        {
            const float A = Turn + 2 * PI * I / Sides;
            P.Add(FVector2f(X + Radius * FMath::Sin(A), Y - Radius * FMath::Cos(A)));
        }
        Lines(MoveTemp(P));
    };
    switch (Shape)
    {
    case worldbrowser::Shape::Arrow:
    {
        const float A = float(FMath::DegreesToRadians(Angle));
        const FVector2f Up(FMath::Sin(A), -FMath::Cos(A)), Side(-Up.Y, Up.X);
        const FVector2f C(X, Y), Tip = C + Up * R;
        Lines(TArray<FVector2f>{C - Up * R, Tip});
        Lines(TArray<FVector2f>{Tip - Up * (R * .6f) + Side * (R * .5f), Tip, Tip - Up * (R * .6f) - Side * (R * .5f)});
        break;
    }
    case worldbrowser::Shape::Wave:
    {
        TArray<FVector2f> P;
        for (int32 I = 0; I <= 16; ++I)
            P.Add(FVector2f(X - R + 2 * R * I / 16.f, Y + R * .4f * FMath::Sin(I / 16.f * 4 * PI)));
        Lines(MoveTemp(P));
        break;
    }
    case worldbrowser::Shape::Circle:
        Ring(18, R * .85f, 0);
        break;
    case worldbrowser::Shape::Star:
        for (int32 I = 0; I < 3; ++I)
        {
            const float A = PI * I / 3;
            Lines(TArray<FVector2f>{FVector2f(X - R * FMath::Sin(A), Y + R * FMath::Cos(A)), FVector2f(X + R * FMath::Sin(A), Y - R * FMath::Cos(A))});
        }
        break;
    case worldbrowser::Shape::Triangle:
        Ring(3, R, 0);
        break;
    case worldbrowser::Shape::Square:
        Ring(4, R * 1.1f, PI / 4);
        break;
    }
}
} // namespace

// ---------------------------------------------------------------------------------------------
// The browser page.

class SWorldBrowser final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SWorldBrowser) {}
    SLATE_END_ARGS()

    void Construct(const FArguments&, UWorldBrowserFeature* Owner) { Feature = Owner; }
    bool SupportsKeyboardFocus() const override { return true; }
    FVector2D ComputeDesiredSize(float) const override { return FVector2D(1600, 900); }

    FReply OnKeyDown(const FGeometry&, const FKeyEvent& Event) override
    {
        if (!Feature.IsValid())
            return FReply::Unhandled();
        const FKey Key = Event.GetKey();
        const TArray<FString> Rows = RowIds();
        if (Key == EKeys::Escape)
            Feature->CloseBrowser();
        else if (Key == EKeys::Up || Key == EKeys::Down)
            Selected = (Selected + (Key == EKeys::Down ? 1 : Rows.Num() - 1)) % FMath::Max(1, Rows.Num());
        else if (Key == EKeys::Left || Key == EKeys::Right)
            Change(Rows.IsValidIndex(Selected) ? Rows[Selected] : FString(), Key == EKeys::Right ? 1 : -1);
        else if (Key == EKeys::Enter && !Event.IsRepeat())
            Activate(Rows.IsValidIndex(Selected) ? Rows[Selected] : FString());
        else
            return FReply::Unhandled();
        return FReply::Handled();
    }

    FReply OnMouseWheel(const FGeometry&, const FPointerEvent& Event) override
    {
        if (Feature.IsValid())
            Event.GetWheelDelta() > 0 ? Feature->ZoomIn() : Feature->ZoomOut();
        return FReply::Handled();
    }

    FReply OnMouseButtonDown(const FGeometry& G, const FPointerEvent& Event) override
    {
        if (!Feature.IsValid() || Event.GetEffectingButton() != EKeys::LeftMouseButton)
            return FReply::Unhandled();
        const float S = ScaleOf(G);
        const FVector2f Local = FVector2f(G.AbsoluteToLocal(Event.GetScreenSpacePosition())) / S;
        // A row?
        const TArray<FString> Rows = RowIds();
        for (int32 I = 0; I < Rows.Num(); ++I)
            if (Local.X >= 50 && Local.X < 600 && Local.Y >= RowTop + I * RowH && Local.Y < RowTop + (I + 1) * RowH)
            {
                Selected = I;
                Activate(Rows[I]);
                return FReply::Handled();
            }
        // The map: pick the nearest cell in front.
        const worldbrowser::Session* Session = Feature->LocalSession();
        if (!Session || !InMap(Local))
            return FReply::Handled();
        const planet::World& W = Session->world();
        const worldbrowser::Projection P = Projection(W);
        int32 Best = -1;
        float BestD = 1e9f;
        for (int32 I = 0; I < W.size(); ++I)
        {
            FVector2f At;
            if (ToMap(P, W.grid.points[size_t(I)], At))
                if (const float D = FVector2f::DistSquared(At, Local); D < BestD)
                    BestD = D, Best = I;
        }
        if (Best >= 0)
            Feature->SelectReach(Best);
        return FReply::Handled();
    }

    int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&,
                  bool) const override;
    // Progress and zoom move every frame.
    virtual bool ComputeVolatility() const override { return true; }

private:
    TWeakObjectPtr<UWorldBrowserFeature> Feature;
    int32 Selected = 0;
    static constexpr float RowTop = 372, RowH = 37;
    static constexpr float MapX = 640, MapY = 40, MapW = 920, MapH = 560;
    static constexpr float MapR = 250; // Pixels per planet radius at zoom 1.

    static float ScaleOf(const FGeometry& G) { return FMath::Min(G.GetLocalSize().X / 1600.f, G.GetLocalSize().Y / 900.f); }
    static bool InMap(FVector2f P) { return P.X >= MapX && P.X < MapX + MapW && P.Y >= MapY && P.Y < MapY + MapH; }

    worldbrowser::Projection Projection(const planet::World& W) const
    {
        worldbrowser::Projection P = worldbrowser::projectionOf(W, Feature->GetBrowser().view());
        P.zoom = Feature->DisplayZoom(FPlatformTime::Seconds());
        return P;
    }
    bool ToMap(const worldbrowser::Projection& P, planet::V Point, FVector2f& At) const
    {
        double X, Y;
        if (!P.project(Point, X, Y))
            return false;
        At = FVector2f(MapX + MapW / 2 + float(X) * MapR, MapY + MapH / 2 - float(Y) * MapR);
        return InMap(At);
    }

    TArray<FString> RowIds() const
    {
        TArray<FString> Rows = {TEXT("SCALE"), TEXT("LAYER"), TEXT("INSPECT"), TEXT("FOLLOW MY REACH")};
        if (Feature.IsValid() && Feature->IsHost())
            Rows.Add(TEXT("GENERATION"));
        Rows.Append({TEXT("CAPTIONS"), TEXT("HIGH CONTRAST"), TEXT("SHAPE SIGNS"), TEXT("REDUCED MOTION"), TEXT("FOLIAGE"), TEXT("RETURN TO RIDER")});
        return Rows;
    }

    FString Value(const FString& Id) const
    {
        const worldbrowser::Options& O = Feature->GetOptions();
        auto OnOff = [](bool b) { return FString(b ? TEXT("ON") : TEXT("OFF")); };
        if (Id == TEXT("SCALE"))
            return worldbrowser::scaleName(Feature->GetBrowser().view().scale);
        if (Id == TEXT("LAYER"))
            return Feature->CurrentLayer() ? WorldBrowserText(Feature->CurrentLayer()->label()) : FString();
        if (Id == TEXT("INSPECT"))
            return Feature->IsInspecting() ? TEXT("TECHNICAL LAYERS SHOWN") : TEXT("OFF");
        if (Id == TEXT("GENERATION"))
        {
            const AWorldBrowserState* State = AWorldBrowserState::Find(Feature->GetWorld());
            return State && State->IsPaused() ? TEXT("PAUSED") : TEXT("RUNNING");
        }
        if (Id == TEXT("CAPTIONS"))
            return OnOff(O.captions);
        if (Id == TEXT("HIGH CONTRAST"))
            return OnOff(O.highContrast);
        if (Id == TEXT("SHAPE SIGNS"))
            return OnOff(O.shapeSigns);
        if (Id == TEXT("REDUCED MOTION"))
            return OnOff(O.reducedMotion);
        if (Id == TEXT("FOLIAGE"))
            return worldbrowser::foliageName(O.foliage);
        return FString();
    }

    void Change(const FString& Id, int32 Delta)
    {
        worldbrowser::Options O = Feature->GetOptions();
        if (Id == TEXT("SCALE"))
            Delta > 0 ? Feature->ZoomIn() : Feature->ZoomOut();
        else if (Id == TEXT("LAYER"))
            Feature->CycleLayer(Delta);
        else if (Id == TEXT("INSPECT"))
            Feature->SetInspecting(!Feature->IsInspecting());
        else if (Id == TEXT("GENERATION"))
        {
            const AWorldBrowserState* State = AWorldBrowserState::Find(Feature->GetWorld());
            Feature->RequestGeneration(State && State->IsPaused() ? worldbrowser::Request::Resume : worldbrowser::Request::Pause);
        }
        else if (Id == TEXT("FOLIAGE"))
        {
            O.foliage = (O.foliage + Delta + 3) % 3;
            Feature->SetOptions(O);
        }
        else if (Id == TEXT("CAPTIONS") || Id == TEXT("HIGH CONTRAST") || Id == TEXT("SHAPE SIGNS") || Id == TEXT("REDUCED MOTION"))
        {
            bool& bOption = Id == TEXT("CAPTIONS") ? O.captions : Id == TEXT("HIGH CONTRAST") ? O.highContrast : Id == TEXT("SHAPE SIGNS") ? O.shapeSigns : O.reducedMotion;
            bOption = !bOption;
            Feature->SetOptions(O);
        }
    }

    void Activate(const FString& Id)
    {
        if (Id == TEXT("RETURN TO RIDER"))
            Feature->CloseBrowser();
        else if (Id == TEXT("FOLLOW MY REACH"))
            Feature->SelectReach(Feature->GetBrowser().view().riderCell);
        else
            Change(Id, 1);
    }
};

int32 SWorldBrowser::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
                             const FWidgetStyle&, bool) const
{
    if (!Feature.IsValid())
        return Layer;
    const float S = ScaleOf(G);
    if (S <= 0)
        return Layer;
    const worldbrowser::Options& O = Feature->GetOptions();
    const worldbrowser::Palette Pal = worldbrowser::paletteFor(O.highContrast);
    const FLinearColor TextColour = WorldBrowserColour(Pal.text), DimColour = WorldBrowserColour(Pal.dim), AccentColour = WorldBrowserColour(Pal.accent);
    const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
    auto Geo = [&](float X, float Y, float W, float H) {
        return G.ToPaintGeometry(FVector2f(W * S, H * S), FSlateLayoutTransform(FVector2f(X * S, Y * S)));
    };
    auto Box = [&](float X, float Y, float W, float H, FLinearColor C, int32 Above = 1) {
        FSlateDrawElement::MakeBox(Out, Layer + Above, Geo(X, Y, W, H), White, ESlateDrawEffect::None, C);
    };
    auto Label = [&](float X, float Y, float Size, const FString& Value, FLinearColor C) {
        FSlateDrawElement::MakeText(Out, Layer + 3, Geo(X, Y, 1500, Size * 2), Value, FSlateFontInfo(WorldBrowserFont(), Size * S),
                                    ESlateDrawEffect::None, C);
    };
    // Lines in pixels, from layout units.
    auto Px = [&](FVector2f P) { return P * S; };

    Box(0, 0, 1600, 900, WorldBrowserColour(Pal.panel), 0);

    // F01: the world, its age, progress and save state.
    const AWorldBrowserState* State = AWorldBrowserState::Find(Feature->GetWorld());
    const worldbrowser::Session* Session = Feature->LocalSession();
    Label(50, 34, 44, TEXT("WORLD BROWSER"), TextColour);
    if (!State || !Session)
    {
        Label(52, 120, 20, TEXT("WAITING FOR THE HOST'S WORLD"), DimColour);
        return Layer + 4;
    }
    const worldbrowser::Settings Set = State->GetSettings();
    Label(52, 112, 19, FString::Printf(TEXT("SEED %u  /  DEPTH %d  /  %d CELLS"), Set.seed, Set.depth, Session->world().size()), TextColour);
    Label(52, 142, 19, FString::Printf(TEXT("AGE %s"), *WorldBrowserText(worldbrowser::ageText(Session->step(), Session->world().geology))), TextColour);
    Box(52, 180, 500, 14, WorldBrowserColour(Pal.dim, .35f));
    Box(52, 180, 500 * float(Session->progress()), 14, AccentColour, 2);
    Label(52, 200, 17, FString::Printf(TEXT("STEP %d OF %d  /  %s"), Session->step(), Set.target, *State->GetStatus()), TextColour);
    Label(52, 228, 15, State->GetSaveStatus(), DimColour);
    Label(52, 254, 15,
          FString::Printf(TEXT("PLANET SIMULATION %u  /  SAVE FORMAT %u%s"), planetground::kSimulationVersion, worldbrowser::kSaveVersion,
                          State->IsDesynced() ? TEXT("  /  THIS COPY DIFFERS FROM THE HOST'S") : State->IsVerified() ? TEXT("  /  MATCHES THE HOST") : TEXT("")),
          State->IsDesynced() ? AccentColour : DimColour);
    Label(52, 280, 15,
          Feature->IsHost() ? FString(TEXT("YOU HOST. FRIENDS WHO JOIN NEVER CHANGE THESE SETTINGS."))
                            : FString(TEXT("THE HOST SETS THE WORLD. JOINING NEVER CHANGES GENERATION.")),
          DimColour);
    int32 RiderCell = -1;
    double Bearing = 0;
    bool bOnPlanet = false;
    Feature->LocateRider(RiderCell, Bearing, bOnPlanet);
    Label(52, 306, 15,
          bOnPlanet ? FString::Printf(TEXT("YOUR HORSE: CELL %d, HEADING %s (%.0f)"), RiderCell, *FString(worldbrowser::compass(Bearing)), Bearing)
                    : FString(TEXT("YOUR HORSE IS IN THE ARENA. SHOWING THE FIRST PLACE TO RIDE.")),
          DimColour);

    // Rows.
    const TArray<FString> Rows = RowIds();
    for (int32 I = 0; I < Rows.Num(); ++I)
    {
        const float Y = RowTop + I * RowH;
        const bool bSel = I == Selected;
        if (bSel)
        {
            Box(46, Y + 2, 560, RowH - 4, WorldBrowserColour(Pal.accent, O.highContrast ? 1.f : .9f));
        }
        const FLinearColor C = bSel ? WorldBrowserColour(Pal.panel) : TextColour;
        Label(58, Y + 4, 19, Rows[I], C);
        const FString V = Value(Rows[I]);
        if (!V.IsEmpty())
            Label(300, Y + 4, 19, bSel ? TEXT("< ") + V + TEXT(" >") : V, bSel ? C : DimColour);
    }

    // F02/F03: the map.
    const planet::World& W = Session->world();
    const worldbrowser::Projection P = Projection(W);
    const worldbrowser::LayerProvider* LayerP = Feature->CurrentLayer();
    // Squares a little larger than the mean cell spacing, so neighbours overlap without gaps.
    const float Cell = FMath::Max(3.f, float(1.35 * 3.6 / std::sqrt(double(W.size())) * MapR * P.zoom));
    Box(MapX, MapY, MapW, MapH, WorldBrowserColour(O.highContrast ? worldbrowser::Rgb{0, 0, 0} : worldbrowser::Rgb{6, 10, 9}), 1);
    for (int32 I = 0; I < W.size(); ++I)
    {
        FVector2f At;
        if (!LayerP || !ToMap(P, W.grid.points[size_t(I)], At))
            continue;
        const worldbrowser::LayerSample Sample = LayerP->sample(W, I);
        const float Half = Cell / 2;
        const float X0 = FMath::Max(MapX, At.X - Half), Y0 = FMath::Max(MapY, At.Y - Half);
        const float X1 = FMath::Min(MapX + MapW, At.X + Half), Y1 = FMath::Min(MapY + MapH, At.Y + Half);
        if (X1 > X0 && Y1 > Y0)
            Box(X0, Y0, X1 - X0, Y1 - Y0, WorldBrowserColour(worldbrowser::layerColour(Sample, O.highContrast)), 2);
    }
    // The selected reach and its outlet, unless the world has moved on under it.
    const FString Stale = Feature->GetSelection().valid() ? Feature->CheckSelection() : FString();
    if (Feature->GetSelection().valid() && Stale.IsEmpty())
    {
        TArray<FVector2f> Path;
        for (int32 C : Feature->GetSelection().outlet)
        {
            FVector2f At;
            if (ToMap(P, W.grid.points[size_t(C)], At))
                Path.Add(Px(At));
        }
        if (Path.Num() >= 2)
            FSlateDrawElement::MakeLines(Out, Layer + 4, G.ToPaintGeometry(), Path, ESlateDrawEffect::None, WorldBrowserColour(Pal.outlet), true,
                                         4 * S);
    }
    // The rider, heading up.
    FVector2f RiderAt;
    if (worldbrowser::validCell(W, RiderCell) && ToMap(P, W.grid.points[size_t(RiderCell)], RiderAt))
        FSlateDrawElement::MakeLines(Out, Layer + 5, G.ToPaintGeometry(),
                                     TArray<FVector2f>{Px(RiderAt + FVector2f(0, -16)), Px(RiderAt + FVector2f(11, 11)), Px(RiderAt + FVector2f(-11, 11)),
                                      Px(RiderAt + FVector2f(0, -16))},
                                     ESlateDrawEffect::None, WorldBrowserColour(Pal.rider), true, 3 * S);
    // North, so a heading-up map still reads.
    {
        const float A = float(FMath::DegreesToRadians(-Feature->GetBrowser().view().bearing));
        const FVector2f C(MapX + MapW - 50, MapY + 50), Up(FMath::Sin(A), -FMath::Cos(A));
        WorldBrowserSign(Out, Layer + 5, G, worldbrowser::Shape::Arrow, C.X * S, C.Y * S, 18 * S, -Feature->GetBrowser().view().bearing, TextColour, 2 * S);
        Label(C.X - 6 + Up.X * 34, C.Y - 14 + Up.Y * 34, 15, TEXT("N"), TextColour);
    }
    Label(MapX + 14, MapY + 10, 17, worldbrowser::scaleName(Feature->GetBrowser().view().scale), TextColour);

    // The inspector: the selected (or rider's) cell.
    const int32 Focus = Feature->GetSelection().valid() && Stale.IsEmpty() ? Feature->GetSelection().cell : Feature->GetBrowser().view().focus;
    float Y = MapY + MapH + 14;
    if (!Feature->LastRejection().IsEmpty() || !Stale.IsEmpty())
    {
        Label(MapX, Y, 17, Stale.IsEmpty() ? Feature->LastRejection() : Stale, AccentColour);
        Y += 30;
    }
    if (worldbrowser::validCell(W, Focus))
    {
        Label(MapX, Y, 17, FString::Printf(TEXT("CELL %d"), Focus), TextColour);
        // Three columns: layers in two, signs in the third.
        const TArray<const worldbrowser::LayerProvider*> Visible = Feature->VisibleLayers();
        const int32 PerColumn = FMath::Max(1, (Visible.Num() + 1) / 2);
        for (int32 N = 0; N < Visible.Num(); ++N)
        {
            const worldbrowser::LayerSample Sample = Visible[N]->sample(W, Focus);
            Label(MapX + (N / PerColumn) * 310, Y + 28 + (N % PerColumn) * 22, 14,
                  WorldBrowserText(Visible[N]->label()) + TEXT("  ") + WorldBrowserText(Sample.text), Sample.supported ? TextColour : DimColour);
        }
        // F04: signs that apply here. Inspection also lists the others, with why they are not shown.
        float SX = MapX + 640, SY = Y + 28;
        for (const worldbrowser::Indicator& I : Feature->GetIndicators().at(W, Focus))
        {
            const bool bShow = I.supported && I.active;
            if (!bShow && !Feature->IsInspecting())
                continue;
            const FLinearColor C = bShow ? WorldBrowserColour(Pal.sign[size_t(I.sign)]) : DimColour;
            if (O.shapeSigns)
                WorldBrowserSign(Out, Layer + 5, G, worldbrowser::shapeOf(I.sign), (SX + 10) * S, (SY + 11) * S, 8 * S,
                                 I.bearing - Feature->GetBrowser().view().bearing, C, 2 * S);
            else
                Box(SX + 3, SY + 5, 13, 13, C, 5);
            const FString What = bShow ? WorldBrowserText(I.caption)
                                 : FString(worldbrowser::signName(I.sign)) + TEXT(": ") + (I.supported ? FString(TEXT("NOT HERE")) : WorldBrowserText(I.caption));
            Label(SX + 26, SY, 14, What, C);
            SY += 22;
        }
    }
    Label(50, 860, 14, TEXT("UP/DOWN CHOOSE   LEFT/RIGHT CHANGE   ENTER SELECT   CLICK THE MAP TO FOLLOW A REACH   WHEEL ZOOMS   ESC RETURNS TO YOUR HORSE"), DimColour);
    return Layer + 6;
}

// ---------------------------------------------------------------------------------------------
// Riding captions.

class SWorldBrowserHud final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SWorldBrowserHud) {}
    SLATE_END_ARGS()
    void Construct(const FArguments&, UWorldBrowserFeature* Owner)
    {
        Feature = Owner;
        SetVisibility(EVisibility::HitTestInvisible);
    }
    FVector2D ComputeDesiredSize(float) const override { return FVector2D(1600, 900); }

    int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&,
                  bool) const override
    {
        if (!Feature.IsValid() || Feature->IsBrowserOpen() || !Feature->GetOptions().captions || Feature->Captions().IsEmpty())
            return Layer;
        const worldbrowser::Options& O = Feature->GetOptions();
        const worldbrowser::CaptionStyle Style = worldbrowser::captionStyle(O);
        const worldbrowser::Palette Pal = worldbrowser::paletteFor(O.highContrast);
        const float S = FMath::Min(G.GetLocalSize().X / 1600.f, G.GetLocalSize().Y / 900.f);
        const float Size = 18 * float(Style.scale);
        const FSlateFontInfo Font(WorldBrowserFont(), Size * S);
        const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
        // Bottom centre, small and low, so the route ahead and other riders stay visible.
        float Y = 900 - 40 - Feature->Captions().Num() * (Size * 2.f);
        for (const UWorldBrowserFeature::FCaption& C : Feature->Captions())
        {
            const float TextW = Measure->Measure(C.Text, FSlateFontInfo(WorldBrowserFont(), Size)).X;
            const float Icon = O.shapeSigns ? Size * 1.6f : 0;
            const float W = TextW + Icon + 28, X = 800 - W / 2;
            FSlateDrawElement::MakeBox(Out, Layer + 1, G.ToPaintGeometry(FVector2f(W * S, Size * 1.8f * S), FSlateLayoutTransform(FVector2f(X * S, Y * S))),
                                       FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None,
                                       WorldBrowserColour(Style.back, float(Style.backAlpha)));
            if (O.shapeSigns)
                WorldBrowserSign(Out, Layer + 2, G, worldbrowser::shapeOf(C.Sign), (X + 14 + Size * .6f) * S, (Y + Size * .9f) * S, Size * .5f * S, C.Angle,
                                 WorldBrowserColour(O.highContrast ? Pal.sign[size_t(C.Sign)] : Style.text), 2 * S);
            FSlateDrawElement::MakeText(Out, Layer + 2,
                                        G.ToPaintGeometry(FVector2f(TextW * S + 10, Size * 2 * S), FSlateLayoutTransform(FVector2f((X + 14 + Icon) * S, (Y + Size * .1f) * S))),
                                        C.Text, Font, ESlateDrawEffect::None, WorldBrowserColour(Style.text));
            Y += Size * 2.f;
        }
        return Layer + 3;
    }

    // Repaint every frame: captions come and go on a timer.
    virtual bool ComputeVolatility() const override { return true; }

private:
    TWeakObjectPtr<UWorldBrowserFeature> Feature;
};

TSharedRef<SWidget> WorldBrowserWidgets::MakeBrowser(UWorldBrowserFeature* Feature)
{
    return SNew(SWorldBrowser, Feature);
}

TSharedRef<SWidget> WorldBrowserWidgets::MakeHud(UWorldBrowserFeature* Feature)
{
    return SNew(SWorldBrowserHud, Feature);
}
