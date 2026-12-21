#include "Features/WorldBrowser/WorldBrowserProbe.h"

#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "Features/GlobeEntry/GlobeEntryActor.h"
#include "Features/WorldBrowser/WorldBrowserActor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Pasture.h"

namespace
{
constexpr float WorldBrowserProbeTimeout = 80; // test-server.sh gives up at 90 s.
}

void UWorldBrowserProbe::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    const AGameStateBase* GameState = GetWorld()->GetGameState();
    if (GetNetMode() == NM_ListenServer && Horse && Horse->IsLocallyControlled() && GameState && GameState->PlayerArray.Num() >= 2)
    {
        Drive(*Horse, DeltaTime);
        Elapsed += DeltaTime;
    }
}

void UWorldBrowserProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    PhaseTime += DeltaTime;
    UWorldBrowserFeature* Feature = GetWorld()->GetSubsystem<UWorldBrowserFeature>();
    const AWorldBrowserState* State = AWorldBrowserState::Find(GetWorld());
    UWorldBrowserRider* Rider = Self.FindComponentByClass<UWorldBrowserRider>();
    APlayerController* PC = Cast<APlayerController>(Self.GetController());
    if (Elapsed > WorldBrowserProbeTimeout)
        return Fail(FString::Printf(TEXT("stuck in phase %d after %.0f s (state %d, step %d, verified step %d)"), Phase, Elapsed, State != nullptr,
                                    State ? State->GetCompletedStep() : -1, State ? State->VerifiedStep() : -1));
    if (!Feature || !State || !Rider || !PC)
        return;
    if (State->IsDesynced())
        return Fail(TEXT("this client's world differs from the server's"));
    const worldbrowser::Session* Session = Feature->LocalSession();
    const worldbrowser::Settings Set = State->GetSettings();

    switch (Phase)
    {
    case 0:
    {
        // The host's world, rebuilt here and checked against the server's digest at the target.
        if (!Session || Session->step() != Set.target || !State->IsVerified() || State->VerifiedStep() != Set.target)
            return;
        const UGlobeEntryRider* Globe = Self.FindComponentByClass<UGlobeEntryRider>();
        if (!Globe || !Globe->HasArrived())
            return;
        Settled = Self.GetCharacterMovement()->IsFalling() ? 0 : Settled + DeltaTime;
        if (Settled < 0.5f)
            return;
        SeedBefore = int32(Set.seed);
        GenerationBefore = State->GetGeneration();
        bPausedBefore = State->IsPaused();
        RepliesBefore = Rider->Replies;
        Original = Feature->GetOptions();
        if (Feature->IsHost())
        {
            Feature->RequestGeneration(worldbrowser::Request::Pause);
            Feature->RequestGeneration(worldbrowser::Request::Resume);
        }
        else
        {
            Feature->RequestGeneration(worldbrowser::Request::NewWorld, {Set.seed + 1, Set.depth, Set.target});
            Feature->RequestGeneration(worldbrowser::Request::Pause);
        }
        return Next();
    }
    case 1:
    {
        if (Rider->Replies < RepliesBefore + 2 || PhaseTime < 1.0f)
            return;
        if (Feature->IsHost())
        {
            if (Rider->Accepted < 2 || State->IsPaused())
                return Fail(FString::Printf(TEXT("the host's pause and resume were not both accepted (%d accepted, paused %d): %s"), Rider->Accepted,
                                            State->IsPaused(), *Rider->LastReason));
            Rejection = TEXT("host pause and resume accepted");
        }
        else
        {
            if (Rider->Accepted != 0)
                return Fail(FString::Printf(TEXT("the server accepted %d generation change(s) from a joining client"), Rider->Accepted));
            if (!Rider->LastReason.Contains(TEXT("ONLY THE HOST")))
                return Fail(FString::Printf(TEXT("refused without the reason: '%s'"), *Rider->LastReason));
            if (int32(State->GetSettings().seed) != SeedBefore || State->GetGeneration() != GenerationBefore || State->IsPaused() != bPausedBefore)
                return Fail(FString::Printf(TEXT("generation changed after refusal: seed %d->%u, generation %d->%d, paused %d->%d"), SeedBefore,
                                            State->GetSettings().seed, GenerationBefore, State->GetGeneration(), bPausedBefore, State->IsPaused()));
            Rejection = Rider->LastReason;
        }
        // Captions off first: riding must caption nothing.
        worldbrowser::Options O = Original;
        O.captions = false;
        O.highContrast = false;
        O.reducedMotion = false;
        Feature->SetOptions(O, false);
        Self.RequestGait(EHorseGait::Gallop);
        return Next();
    }
    case 2:
    {
        Self.AddMovementInput(FVector::ForwardVector);
        Feature->UpdateCaptions();
        if (!Feature->Captions().IsEmpty())
            return Fail(FString::Printf(TEXT("captioned '%s' with captions off"), *Feature->Captions()[0].Text));
        if (PhaseTime < 1.0f)
            return;
        worldbrowser::Options O = Feature->GetOptions();
        O.captions = O.highContrast = O.reducedMotion = true;
        Feature->SetOptions(O, false);
        return Next();
    }
    case 3:
    {
        // On the live route with captions, high contrast and reduced motion.
        Self.AddMovementInput(FVector::ForwardVector);
        int32 Cell = -1;
        double Bearing = 0;
        bool bOnPlanet = false;
        if (!Feature->LocateRider(Cell, Bearing, bOnPlanet) || !bOnPlanet)
            return Fail(TEXT("the rider is not on the planet"));
        for (const auto& C : Feature->Captions())
            if (C.Sign == worldbrowser::Sign::Wind && C.Text.Contains(TEXT("WIND BLOWING")))
                CaptionSeen = C.Text;
        if (CaptionSeen.IsEmpty())
            return PhaseTime > 3 ? Fail(FString::Printf(TEXT("no wind caption at cell %d after 3 s (%d captions)"), Cell, Feature->Captions().Num())) : void();
        const double Contrast = worldbrowser::captionContrastOnBright(worldbrowser::captionStyle(Feature->GetOptions()));
        if (Contrast < 7)
            return Fail(FString::Printf(TEXT("high contrast captions only %.1f:1 over a bright sky"), Contrast));
        if (PhaseTime < 1.5f)
            return;
        return Next();
    }
    case 4:
    {
        if (Self.GetVelocity().Size2D() > 50 && PhaseTime < 3)
            return; // Let the horse stop before reading the camera.
        // A known camera yaw, so the browser must carry this value and give it back.
        const double YawBefore = 37.0;
        PC->SetControlRotation(FRotator(0, YawBefore, 0));
        if (!Feature->OpenBrowser())
            return Fail(TEXT("the browser did not open"));
        const worldbrowser::View View = Feature->GetBrowser().view();
        if (View.scale != worldbrowser::Scale::Globe || FMath::Abs(FRotator::NormalizeAxis(View.riderYaw - YawBefore)) > 0.01)
            return Fail(TEXT("the browser did not open on the globe at the rider's yaw"));
        // Technical layers stay hidden by default.
        for (const auto* L : Feature->VisibleLayers())
            if (L->technical())
                return Fail(FString::Printf(TEXT("technical layer %hs visible by default"), L->id().c_str()));
        if (Feature->IsInspecting() || Feature->SetLayer(TEXT("plate")))
            return Fail(TEXT("the plate layer can be chosen without inspection"));
        // Select the rider's reach and follow its outlet.
        if (const FString Why = Feature->SelectReach(View.riderCell); !Why.IsEmpty())
            return Fail(FString::Printf(TEXT("could not select the rider's reach at %d: %s"), View.riderCell, *Why));
        const worldbrowser::RegionRef& Reach = Feature->GetSelection();
        if (Reach.outlet.size() < 2 || !Feature->CheckSelection().IsEmpty())
            return Fail(FString::Printf(TEXT("reach at %d has %d outlet cells: %s"), Reach.cell, int32(Reach.outlet.size()), *Feature->CheckSelection()));
        // Biome and sky at the reach.
        const planet::World& W = Feature->LocalSession()->world();
        if (!Feature->SetLayer(TEXT("biome")) || !Feature->SetLayer(TEXT("sky")))
            return Fail(TEXT("biome or sky layer missing"));
        const worldbrowser::LayerSample Biome = Feature->GetLayers().find("biome")->sample(W, Reach.cell);
        const worldbrowser::LayerSample Sky = Feature->GetLayers().find("sky")->sample(W, Reach.cell);
        if (!Biome.supported || Biome.category <= 0 || !Sky.supported || Sky.text.find("CLOUD") == std::string::npos)
            return Fail(FString::Printf(TEXT("biome '%hs' or sky '%hs' unreadable at %d"), Biome.text.c_str(), Sky.text.c_str(), Reach.cell));
        // Scales keep the focus and bearing; reduced motion cuts instantly.
        for (worldbrowser::Scale Want : {worldbrowser::Scale::Regional, worldbrowser::Scale::Trail})
        {
            Feature->ZoomIn();
            const worldbrowser::View Now = Feature->GetBrowser().view();
            if (Now.scale != Want || Now.focus != Reach.cell || Now.bearing != View.bearing)
                return Fail(FString::Printf(TEXT("%hs lost the focus or bearing (%d, %.2f)"), worldbrowser::scaleName(Want), Now.focus, Now.bearing));
            if (Feature->DisplayZoom(FPlatformTime::Seconds()) != worldbrowser::zoomOf(Want))
                return Fail(TEXT("reduced motion still animates the zoom"));
        }
        worldbrowser::Options O = Feature->GetOptions();
        O.reducedMotion = false;
        Feature->SetOptions(O, false);
        Feature->ZoomOut();
        if (Feature->DisplayZoom(FPlatformTime::Seconds()) == worldbrowser::zoomOf(worldbrowser::Scale::Regional))
            return Fail(TEXT("normal motion did not ease the zoom, so the reduced-motion check proves nothing"));
        // Something turns the camera while browsing; returning still restores the rider's yaw.
        PC->SetControlRotation(FRotator(0, YawBefore + 90, 0));
        Feature->CloseBrowser();
        const double YawAfter = PC->GetControlRotation().Yaw;
        if (Feature->IsBrowserOpen() || FMath::Abs(FRotator::NormalizeAxis(YawAfter - YawBefore)) > 0.01)
            return Fail(FString::Printf(TEXT("returned at yaw %.3f instead of %.3f"), YawAfter, YawBefore));
        Readout = FString::Printf(TEXT("reach %d -> %d cells to %d, %hs, %hs, bearing %.1f"), Reach.cell, int32(Reach.outlet.size()), Reach.outlet.back(),
                                  Biome.text.c_str(), Sky.text.c_str(), View.bearing);
        Feature->SetOptions(Original, false);
        Pass(FString::Printf(TEXT("world matched at step %d; %s; caption '%s'; %s; yaw restored"), Set.target, *Rejection, *CaptionSeen, *Readout));
        return Next();
    }
    default:
        return;
    }
}
