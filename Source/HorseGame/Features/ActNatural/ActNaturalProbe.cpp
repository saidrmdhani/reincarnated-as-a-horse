#include "Features/ActNatural/ActNaturalProbe.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/ActNatural/ActNatural.h"
#include "Features/MudHoofprints/MudHoofprints.h"
#include "Features/PaddockField/PaddockField.h"
#include "Features/PaddockFlop/PaddockFlop.h"
#include "Features/PaddockMouth/PaddockControls.h"
#include "Features/PaddockMouth/PaddockMouth.h"
#include "Features/PaddockToys/PaddockToys.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/FileManager.h"
#include "InputKeyEventArgs.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "UnrealClient.h"

namespace
{
constexpr float ActNaturalProbeStageSeconds = 8; // one stage never needs half of this
constexpr float ActNaturalProbeDeadline = 55;    // before Tools/test-server.sh gives up
constexpr double ActNaturalProbeLate = 1.5;      // how long the second rider dawdles

void ActNaturalProbeKey(AHorseRunner& Horse, FKey Key, bool bDown)
{
    if (auto* PC = Cast<APlayerController>(Horse.GetController()))
    {
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key, bDown ? IE_Pressed : IE_Released, bDown ? 1 : 0));
    }
}

AHorseRunner* ActNaturalProbePeer(const AHorseRunner& Self)
{
    for (TActorIterator<AHorseRunner> It(Self.GetWorld()); It; ++It)
    {
        if (*It != &Self)
        {
            return *It;
        }
    }
    return nullptr;
}
} // namespace

void UActNaturalProbeFeature::HorseReady(AHorseRunner& Horse)
{
    Super::HorseReady(Horse);
    auto* Probe = Horse.FindComponentByClass<UActNaturalProbe>();
    if (Horse.HasAuthority() && Probe)
    {
        Probe->Prepare(Horse);
    }
}

void UActNaturalProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UActNaturalProbe, bFinal);
}

void UActNaturalProbe::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    // The base class tests dedicated-server clients. The host of a listen server rides as well.
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    const auto* State = GetWorld()->GetGameState();
    if (GetNetMode() == NM_ListenServer && Horse && State && State->PlayerArray.Num() >= 2)
    {
        if (Horse->IsLocallyControlled())
        {
            Drive(*Horse, Delta);
        }
        else
        {
            Watch(*Horse, Delta);
        }
        Elapsed += Delta;
    }
}

void UActNaturalProbe::Prepare(AHorseRunner& Horse)
{
    UWorld& World = *Horse.GetWorld();
    FVector At = Horse.GetActorLocation() + Horse.GetActorForwardVector() * 175;
    At.Z = UPaddockFieldFeature::GroundZ(World, At.X, At.Y) + 24;
    const FTransform Home(FRotator::ZeroRotator, At);
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    Params.bDeferConstruction = true;
    if (auto* Toy = World.SpawnActor<APaddockToy>(APaddockToy::StaticClass(), Home, Params))
    {
        Toy->Kind = EPaddockToy::Bale;
        Toy->FinishSpawning(Home);
    }
}

void UActNaturalProbe::ServerMuddy_Implementation()
{
    if (auto* Coat = GetOwner()->FindComponentByClass<UMudCoat>())
    {
        Coat->Stain();
    }
}

void UActNaturalProbe::ServerFinal_Implementation()
{
    bFinal = true;
}

void UActNaturalProbe::Next()
{
    ++Stage;
    Since = Elapsed;
    bPressed = false;
}

void UActNaturalProbe::Stalled(const TCHAR* What)
{
    Fail(FString::Printf(TEXT("stage %d: %s"), Stage, What));
    Stage = -1;
}

void UActNaturalProbe::Drive(AHorseRunner& Self, float Delta)
{
    auto* Act = Self.FindComponentByClass<UActNatural>();
    auto* Mouth = Self.FindComponentByClass<UPaddockMouth>();
    auto* Body = Self.FindComponentByClass<UPaddockFlop>();
    auto* Coat = Self.FindComponentByClass<UMudCoat>();
    auto* PC = Cast<APlayerController>(Self.GetController());
    if (Stage < 0)
    {
        return;
    }
    if (!Act || !Mouth || !Body || !Coat || !PC)
    {
        if (Elapsed > 15)
        {
            Stalled(TEXT("this horse is missing a paddock component"));
        }
        return;
    }
    using PaddockControls::EAction;
    const auto& Keys = PaddockControls::Current();
    const FKey Natural = Keys.Get(EAction::ActNatural), Bite = Keys.Get(EAction::Bite), Flop = Keys.Get(EAction::Flop);
    const float Age = Elapsed - Since;
    // One tap, held for a few frames.
    const auto Tap = [&](FKey Key, float When)
    {
        if (!bPressed && Age >= When)
        {
            bPressed = true;
            ActNaturalProbeKey(Self, Key, true);
        }
        else if (bPressed && Age > When + .08f)
        {
            ActNaturalProbeKey(Self, Key, false);
        }
    };
    const bool bFalling = Self.GetCharacterMovement()->IsFalling();
    if (Stage < 15 && (Age > ActNaturalProbeStageSeconds || Elapsed > ActNaturalProbeDeadline))
    {
        return Stalled(*FString::Printf(TEXT("stalled; acting %d, grazing %d, holding %d, down %d, falling %d, speed %.0f, hint '%s'"),
                                        Act->IsActing(), Act->IsGrazing(), Mouth->Held() != nullptr, Body->IsDown(), bFalling,
                                        Self.GetVelocity().Size2D(), *Act->Feedback()));
    }

    switch (Stage)
    {
    case 0: // take the bale
        if (!bAsked)
        {
            bAsked = true;
            ServerMuddy();
        }
        Tap(Bite, 2);
        Dropped = Cast<APaddockToy>(Mouth->Held());
        if (Dropped.IsValid() && Coat->IsStained() && Age > 2.5f)
        {
            Next();
        }
        break;
    case 1: // a full mouth: the bale falls and stays in the world
        Tap(Natural, 0);
        if (Act->IsGrazing() && !Mouth->Held() && Act->Lowered() >= 1 && Age > .5f)
        {
            if (!Dropped.IsValid() || FVector::Dist2D(Dropped->GetActorLocation(), Self.GetActorLocation()) > 600)
            {
                return Stalled(TEXT("the dropped bale left the world"));
            }
            Next();
        }
        break;
    case 2: // the same key ends it
        Tap(Natural, 0);
        if (!Act->IsActing() && Act->Lowered() <= 0 && Age > .5f)
        {
            Next();
        }
        break;
    case 3: // gallop away from the bale
        PC->SetControlRotation(FRotator(0, 180, 0));
        if (!bPressed && Age > .3f)
        {
            bPressed = true;
            Self.RequestGait(EHorseGait::Gallop);
            ActNaturalProbeKey(Self, EKeys::W, true);
        }
        if (Age > 1.5f && Self.GetVelocity().Size2D() > 500)
        {
            Next();
        }
        break;
    case 4: // W stays held: the horse still stops and grazes
        Tap(Natural, 0);
        if (Act->IsGrazing() && Age > .5f)
        {
            Next();
        }
        break;
    case 5: // and keeps grazing until the key is let go
        if (!PC->IsInputKeyDown(EKeys::W))
        {
            return Stalled(TEXT("this test let go of W too soon"));
        }
        if (!Act->IsGrazing() || Self.GetVelocity().Size2D() > 40)
        {
            return Stalled(TEXT("a held key broke the act"));
        }
        if (Age > 1)
        {
            ActNaturalProbeKey(Self, EKeys::W, false);
            Next();
        }
        break;
    case 6: // a new push ends it
        if (!bPressed && Age > .3f)
        {
            bPressed = true;
            ActNaturalProbeKey(Self, EKeys::W, true);
        }
        if (bPressed && !Act->IsActing() && Self.GetVelocity().Size2D() > 100)
        {
            ActNaturalProbeKey(Self, EKeys::W, false);
            Next();
        }
        break;
    case 7: // fall over
        Tap(Flop, 1.5f);
        if (Body->IsDown() && Age > 2)
        {
            Next();
        }
        break;
    case 8: // a collapsed horse is refused, and stays down
        Tap(Natural, 0);
        if (Act->IsActing() || !Body->IsDown())
        {
            return Stalled(TEXT("the act bypassed a collapse"));
        }
        if (Age > .8f)
        {
            if (!Act->Feedback().Contains(TEXT("Get up")))
            {
                return Stalled(TEXT("the server never refused a collapsed horse"));
            }
            Next();
        }
        break;
    case 9:
        Tap(Flop, 1);
        if (!Body->IsDown() && Age > 1.5f)
        {
            Next();
        }
        break;
    case 10: // jump
        Tap(EKeys::SpaceBar, 1);
        if (bFalling && Self.GetVelocity().Z > 0 && Age > 1)
        {
            Next();
        }
        break;
    case 11: // refused in the air
        Tap(Natural, .12f);
        if (Act->IsActing())
        {
            return Stalled(TEXT("the act bypassed a landing"));
        }
        if (Act->Feedback().Contains(TEXT("Land")))
        {
            Next();
        }
        else if (Age > 1.2f)
        {
            return Stalled(TEXT("the server never refused a horse in the air"));
        }
        break;
    case 12:
        ActNaturalProbeKey(Self, EKeys::SpaceBar, false);
        ActNaturalProbeKey(Self, Natural, false);
        if (!bFalling && !Act->IsGrazing())
        {
            Tap(Natural, 2);
        }
        if (Act->IsGrazing() && Age > 2.5f)
        {
            Next();
        }
        break;
    case 13: // getting free ends it too
        Tap(Keys.Get(EAction::Release), .3f);
        if (!Act->IsActing() && Age > 1)
        {
            Next();
            ServerFinal();
        }
        break;
    case 14: // graze together; the rider with the higher id waits, then is conspicuously late
    {
        const AHorseRunner* Peer = ActNaturalProbePeer(Self);
        const auto* Other = Peer ? Peer->FindComponentByClass<UActNatural>() : nullptr;
        const auto* Theirs = Peer ? Peer->FindComponentByClass<UActNaturalProbe>() : nullptr;
        if (!Other || !Theirs || !Peer->GetPlayerState() || !Self.GetPlayerState())
        {
            break;
        }
        const bool bLate = Self.GetPlayerState()->GetPlayerId() > Peer->GetPlayerState()->GetPlayerId();
        if (bLate && !(Theirs->bFinal && Other->IsGrazing()))
        {
            // The other rider sets the pace. Only the whole probe has a deadline here.
            Since = Elapsed;
            break;
        }
        Tap(Natural, bLate ? float(ActNaturalProbeLate) : 0);
        if (Act->IsGrazing() && Act->Lowered() >= 1 && Age > .5f)
        {
            Next();
            Stage = 15;
        }
        break;
    }
    case 15:
        if (!Act->IsGrazing())
        {
            return Stalled(TEXT("the horse stopped grazing by itself"));
        }
        if (Age > 2 && !bReported)
        {
            if (!Coat->IsStained())
            {
                return Stalled(TEXT("grazing washed the mud off"));
            }
            bReported = true;
            Pass(TEXT("dropped a bale, stopped from a gallop with W held, was refused collapsed and airborne, got free, and grazes with its mud on"));
        }
        if (bReported && FParse::Param(FCommandLine::Get(), TEXT("ActNaturalView")))
        {
            Capture(Self);
        }
        break;
    default:
        break;
    }
}

void UActNaturalProbe::Watch(AHorseRunner& Peer, float Delta)
{
    const auto* Theirs = Peer.FindComponentByClass<UActNatural>();
    const auto* Coat = Peer.FindComponentByClass<UMudCoat>();
    const AHorseRunner* Self = ActNaturalProbePeer(Peer);
    const auto* Mine = Self ? Self->FindComponentByClass<UActNatural>() : nullptr;
    const auto* MyProbe = Self ? Self->FindComponentByClass<UActNaturalProbe>() : nullptr;
    const bool bBoth = Theirs && Coat && Mine && MyProbe && bFinal && MyProbe->bFinal && Theirs->IsGrazing() && Mine->IsGrazing();
    Together = bBoth ? Together + Delta : 0;
    if (Together > 2)
    {
        const double Apart = FMath::Abs(Theirs->Since() - Mine->Since());
        if (Theirs->Lowered() >= 1 && Coat->IsStained() && Apart > ActNaturalProbeLate - .3)
        {
            Pass(FString::Printf(TEXT("saw its muddy friend graze %.1f s out of step"), Apart));
        }
        else
        {
            Fail(FString::Printf(TEXT("a grazing friend looks wrong: head %.2f down, mud %d, %.2f s apart"), Theirs->Lowered(), Coat->IsStained(), Apart));
        }
    }
    else if (Elapsed > ActNaturalProbeDeadline)
    {
        Fail(TEXT("never saw both horses graze"));
    }
}

void UActNaturalProbe::Capture(AHorseRunner& Self)
{
    static const TCHAR* const Names[] = {TEXT("Chase"), TEXT("Side"), TEXT("Front")};
    if (Shots >= UE_ARRAY_COUNT(Names) || !FApp::CanEverRender())
    {
        return;
    }
    Self.RidingInput.View = Shots == 2 ? FRidingInput::EView::Front : FRidingInput::EView::Chase;
    Self.RidingInput.Orbit = Shots == 1 ? 80 : 20;
    if (Elapsed - Since > 4 + Shots * 2)
    {
        const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("ValidationCaptures/Local/ActNatural"));
        IFileManager::Get().MakeDirectory(*Dir, true);
        FScreenshotRequest::RequestScreenshot(Dir / FString::Printf(TEXT("Grazing-%s.png"), Names[Shots]), true, false);
        ++Shots;
    }
}
