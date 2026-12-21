#include "Features/PlaytestHud/PlaytestHudProbe.h"
#include "Engine/Engine.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "Features/PlaytestHud/PlaytestHud.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Pasture.h"
#include "TimerManager.h"
#include "UnrealClient.h"

namespace
{
const APlayerState* PlaytestPeerState(const UWorld* World, const APlayerState* Mine)
{
    const AGameStateBase* State = World ? World->GetGameState() : nullptr;
    if (!State || !Mine)
        return nullptr;
    for (const APlayerState* PS : State->PlayerArray)
        if (PS && PS != Mine)
            return PS;
    return nullptr;
}

// Both clients agree on roles without talking: the lower player id is the one that changes.
bool PlaytestIsLower(const UWorld* World, const AHorseRunner& Self, bool& bLower)
{
    const APlayerState* Mine = Self.GetPlayerState();
    const APlayerState* Peer = PlaytestPeerState(World, Mine);
    if (!Mine || !Peer)
        return false;
    bLower = Mine->GetPlayerId() < Peer->GetPlayerId();
    return true;
}

void PlaytestPress(const FKey& Key)
{
    FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(Key, FModifierKeysState(), 0, false, 0, 0));
    FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(Key, FModifierKeysState(), 0, false, 0, 0));
}

bool PlaytestNear(float Reading, float Measured, float Tolerance)
{
    return Measured > 0 && FMath::Abs(Reading - Measured) <= Measured * Tolerance;
}
} // namespace

void UPlaytestFpsProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    auto* Hud = GetWorld()->GetSubsystem<UPlaytestHudFeature>();
    if (!Hud)
        return Fail(TEXT("the PlaytestHud feature is missing"));
    if (Phase == 0)
    {
        if (!PlaytestIsLower(GetWorld(), Self, bChanger))
            return;
        Hud->Watch(true);
        GEngine->Exec(GetWorld(), bChanger ? TEXT("t.MaxFPS 24") : TEXT("t.MaxFPS 60"));
        Phase = 1;
        return;
    }
    // This client's own frame timing, measured apart from the counter.
    if (Elapsed >= 3 && Elapsed < 6)
    {
        First.Frames++;
        First.Seconds += DeltaTime;
    }
    if (Elapsed >= 9 && Elapsed < 12)
    {
        Second.Frames++;
        Second.Seconds += DeltaTime;
    }
    const auto& Frames = Hud->Frames();
    if (Phase == 1 && Elapsed >= 6)
    {
        const float Measured = First.Fps();
        if (!Frames.bValid || !PlaytestNear(Frames.Fps, Measured, .2f))
            return Fail(FString::Printf(TEXT("counter read %.1f FPS but frames ran at %.1f"), Frames.Fps, Measured));
        if (bChanger ? Frames.Fps > 30 : Frames.Fps < 40)
            return Fail(FString::Printf(TEXT("counter read %.1f FPS under a %d FPS cap"), Frames.Fps, bChanger ? 24 : 60));
        Before = Frames.Fps;
        // Only the changer raises its cap.
        if (bChanger)
            GEngine->Exec(GetWorld(), TEXT("t.MaxFPS 60"));
        Phase = 2;
        return;
    }
    if (Phase == 2 && Elapsed >= 12)
    {
        const float Measured = Second.Fps();
        if (!Frames.bValid || !PlaytestNear(Frames.Fps, Measured, .2f))
            return Fail(FString::Printf(TEXT("counter read %.1f FPS but frames ran at %.1f"), Frames.Fps, Measured));
        if (Frames.Fps < 40)
            return Fail(FString::Printf(TEXT("counter read %.1f FPS under a 60 FPS cap"), Frames.Fps));
        if (bChanger && Frames.Fps < Before + 12)
            return Fail(FString::Printf(TEXT("raising the cap moved the counter only from %.1f to %.1f"), Before, Frames.Fps));
        if (!bChanger && !PlaytestNear(Frames.Fps, Before, .2f))
            return Fail(FString::Printf(TEXT("the peer's cap change moved this counter from %.1f to %.1f"), Before, Frames.Fps));
        Pass(FString::Printf(TEXT("%s counter %.0f then %.0f FPS, frame timing %.0f then %.0f"),
                             bChanger ? TEXT("changed") : TEXT("steady"), Before, Frames.Fps, First.Fps(), Measured));
    }
}

void UPlaytestPingProbe::SetLag(int32 Ms)
{
#if DO_ENABLE_NET_TEST
    if (UNetDriver* Driver = GetWorld()->GetNetDriver())
    {
        FPacketSimulationSettings Settings = Driver->PacketSimulationSettings;
        Settings.PktLag = Ms;
        Driver->SetPacketSimulationSettings(Settings);
        UE_LOG(LogTemp, Display, TEXT("PlaytestPingProbe outgoing delay %d ms"), Ms);
    }
#endif
}

void UPlaytestPingProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
#if !DO_ENABLE_NET_TEST
    return Fail(TEXT("network emulation is compiled out of this build"));
#else
    auto* Hud = GetWorld()->GetSubsystem<UPlaytestHudFeature>();
    if (!Hud)
        return Fail(TEXT("the PlaytestHud feature is missing"));
    const PlaytestHud::FPing Ping = Hud->Ping();
    const bool bLive = PlaytestHud::PingAvailable(Ping);
    if (Phase == 0)
    {
        if (!PlaytestIsLower(GetWorld(), Self, bDelayed))
            return;
        Hud->Watch(true);
        Phase = 1;
        return;
    }
    if (Phase == 1)
    {
        if (Elapsed >= 2 && bLive && Ping.Ms < 100)
        {
            Baseline = Ping.Ms;
            if (bDelayed)
            {
                SetLag(200);
                LagAt = Elapsed;
            }
            Phase = 2;
        }
        else if (Elapsed > 15)
            Fail(FString::Printf(TEXT("no low ping reading before any delay: %s"), *PlaytestHud::PingValue(Ping)));
        return;
    }
    if (Ping.State == PlaytestHud::EPing::Lost)
        return Fail(TEXT("the reading says the connection is lost"));
    if (bLive)
        OwnPeak = FMath::Max(OwnPeak, Ping.Ms);
    if (bDelayed)
    {
        if (Phase == 2 && Elapsed >= LagAt + 10)
        {
            if (OwnPeak < 150)
                return Fail(FString::Printf(TEXT("200 ms of delay raised the reading only to %.0f ms"), OwnPeak));
            SetLag(0);
            Phase = 3;
        }
        else if (Phase == 3 && bLive && Ping.Ms < 100)
            Pass(FString::Printf(TEXT("ping %.0f ms, %.0f ms under delay, %.0f ms after"), Baseline, OwnPeak, Ping.Ms));
        else if (Phase == 3 && Elapsed > LagAt + 30)
            Fail(FString::Printf(TEXT("the reading stayed at %s after the delay ended"), *PlaytestHud::PingValue(Ping)));
        return;
    }
    // The steady client: the server's measure of the delayed peer replicates here.
    if (const APlayerState* Peer = PlaytestPeerState(GetWorld(), Self.GetPlayerState()))
        PeerPeak = FMath::Max(PeerPeak, Peer->GetPingInMilliseconds());
    if (OwnPeak >= 100)
        return Fail(FString::Printf(TEXT("this reading rose to %.0f ms while only the peer was delayed"), OwnPeak));
    if (Elapsed >= 30)
    {
        if (!bLive)
            return Fail(FString::Printf(TEXT("this reading went from live to %s"), *PlaytestHud::PingValue(Ping)));
        if (PeerPeak < 150)
            return Fail(FString::Printf(TEXT("the peer's server-side ping peaked at %.0f ms; its delay never applied"), PeerPeak));
        Pass(FString::Printf(TEXT("own ping stayed at or below %.0f ms while the peer reached %.0f ms"), OwnPeak, PeerPeak));
    }
#endif
}

void UPlaytestMenuProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    using namespace PlaytestHud;
    auto* Hud = GetWorld()->GetSubsystem<UPlaytestHudFeature>();
    if (!Hud)
        return Fail(TEXT("the PlaytestHud feature is missing"));
    if (Phase == 0)
    {
        if (!PlaytestIsLower(GetWorld(), Self, bRider))
            return;
        Hud->Watch(true);
        if (bRider)
            Self.RequestGait(EHorseGait::Gallop);
        Phase = 1;
        return;
    }
    if (bRider && Elapsed < 4)
        Self.AddMovementInput(Self.GetActorForwardVector());
    if (bRider && Elapsed > 2 && Elapsed < 2.2)
        Self.Jump();
    else if (bRider)
        Self.StopJumping();

    const FSnapshot Snap = Hud->BuildSnapshot();
    auto Value = [&](const TCHAR* Section, const TCHAR* Label) -> FString
    {
        const FRow* Row = Snap.Find(Section, Label);
        return Row ? Row->Value : FString(TEXT("<missing>"));
    };
    const FString Gait = Value(Names::Character, TEXT("GAIT"));
    const FString Footing = Value(Names::Character, TEXT("FOOTING"));
    const float Speed = FCString::Atof(*Value(Names::Character, TEXT("SPEED")));
    if (Elapsed > 1 && Elapsed < 5)
    {
        if (bRider)
        {
            bSawGallop |= Gait == TEXT("GALLOP") && Speed > 6;
            bSawAirborne |= Footing == TEXT("AIRBORNE");
        }
        else
        {
            if (Gait != TEXT("WALK") || Speed > .5f || Footing != TEXT("GROUNDED"))
                return Fail(FString::Printf(TEXT("the still horse read %s, %.1f m/s, %s"), *Gait, Speed, *Footing));
            bSawStill = true;
        }
    }
    if (Elapsed < 6)
        return;

    if (bRider && !(bSawGallop && bSawAirborne))
        return Fail(FString::Printf(TEXT("the menu never showed this horse galloping (%d) and airborne (%d)"), bSawGallop,
                                    bSawAirborne));
    if (!bRider && !bSawStill)
        return Fail(TEXT("never sampled the still horse"));

    TArray<FString> Wrong;
    auto Expect = [&](const TCHAR* Section, const TCHAR* Label, bool bOk)
    {
        if (!bOk)
            Wrong.Add(FString::Printf(TEXT("%s %s = '%s'"), Section, Label, *Value(Section, Label)));
    };
    const APlayerState* Mine = Self.GetPlayerState();
    const FVector At = Self.GetActorLocation() / 100.0;
    TArray<FString> Numbers;
    Value(Names::Character, TEXT("POSITION")).ParseIntoArrayWS(Numbers);
    const bool bPlace = Numbers.Num() >= 3 && FMath::Abs(FCString::Atof(*Numbers[0]) - At.X) < .2 &&
                        FMath::Abs(FCString::Atof(*Numbers[1]) - At.Y) < .2 && FMath::Abs(FCString::Atof(*Numbers[2]) - At.Z) < .2;
    Expect(Names::Character, TEXT("POSITION"), bPlace);
    Expect(Names::Character, TEXT("PLAYER"),
           Mine && Value(Names::Character, TEXT("PLAYER")).Contains(FString::Printf(TEXT("#%d  (YOU)"), Mine->GetPlayerId())));
    // Health and Happiness: the meter's own value when a build has one (#94), otherwise an
    // explicit unavailable row.
    for (const TCHAR* Stat : {TEXT("Health"), TEXT("Happiness")})
    {
        double Meter = 0;
        bool bMeter = false;
        for (const UActorComponent* Part : Self.GetComponents())
            if ((bMeter = PlaytestReadNumber(Part, Stat, Meter)))
                break;
        const FString Label = FString(Stat).ToUpper();
        const FString Shown = Value(Names::Character, *Label);
        Expect(Names::Character, *Label,
               !bMeter ? Shown == TEXT("NOT IN THIS BUILD")
                       : Meter < 0 ? Shown == TEXT("WAITING") : Shown == FString::Printf(TEXT("%lld"), int64(Meter)));
    }
    Expect(Names::Network, TEXT("STATUS"), Value(Names::Network, TEXT("STATUS")) == TEXT("CONNECTED"));
    Expect(Names::Network, TEXT("ROLE"), Value(Names::Network, TEXT("ROLE")) == TEXT("CLIENT"));
    Expect(Names::Network, TEXT("PLAYERS"), Value(Names::Network, TEXT("PLAYERS")) == TEXT("2"));
    Expect(Names::Network, TEXT("PING"), Value(Names::Network, TEXT("PING")).EndsWith(TEXT(" MS")));
    Expect(Names::Network, TEXT("SERVER"), Value(Names::Network, TEXT("SERVER")).StartsWith(TEXT("127.0.0.1")));
    Expect(Names::Performance, TEXT("FPS"), Snap.Find(Names::Performance, TEXT("FPS")) &&
                                                Snap.Find(Names::Performance, TEXT("FPS"))->bAvailable);
    Expect(Names::World, TEXT("MAP"), Value(Names::World, TEXT("MAP")).Contains(TEXT("ENTRY")));
    const FString Features = Value(Names::World, TEXT("FEATURES"));
    Expect(Names::World, TEXT("FEATURES"), Features.Contains(TEXT("PlaytestHud")) && Features.Contains(TEXT("PlaytestMenuProbe")));
    Expect(Names::World, TEXT("WORLD SEED"), Value(Names::World, TEXT("WORLD SEED")) == TEXT("NO GENERATED WORLD"));
    if (Wrong.Num())
        return Fail(FString::Join(Wrong, TEXT("; ")));
    // With nothing on screen and no watcher, the refresh timer must stop: the counters cost nothing.
    Hud->SetOverlays({}, false);
    Hud->Watch(false);
    if (Hud->IsRefreshing())
        return Fail(TEXT("the refresh timer still runs with every overlay off and the menu closed"));
    Hud->Watch(true);
    if (!Hud->IsRefreshing())
        return Fail(TEXT("watching did not start the refresh timer"));
    Pass(FString::Printf(TEXT("%s horse read correctly; %s"), bRider ? TEXT("galloping") : TEXT("still"),
                         *Value(Names::Network, TEXT("PING"))));
}

void UPlaytestHudReviewFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.WorldType != EWorldType::Game || World.GetNetMode() == NM_DedicatedServer || !FApp::CanEverRender())
        return;
    bShots = FParse::Param(FCommandLine::Get(), TEXT("PlaytestHudShots"));
    World.GetTimerManager().SetTimer(Timer, this, &UPlaytestHudReviewFeature::Step, 1.f, true);
}

void UPlaytestHudReviewFeature::Step()
{
    auto* Hud = GetWorld()->GetSubsystem<UPlaytestHudFeature>();
    if (!Hud)
        return;
    const int32 Now = Steps++;
    auto Shot = [](const TCHAR* Name) { FScreenshotRequest::RequestScreenshot(Name, true, true); };
    if (Now == 2)
        Hud->SetOverlays({true, true}, false);
    if (!bShots)
    {
        // Everything visible for the frame-rate capture: both overlays and the open menu.
        if (Now >= 3 && !Hud->IsMenuOpen())
            Hud->ToggleMenu();
        return;
    }
    // The second player boots after this one is welcomed; wait for it before each capture.
    const AGameStateBase* State = GetWorld()->GetGameState();
    if (Now == 4 && (!State || State->PlayerArray.Num() < 2) && ++Held < 60)
    {
        Steps = Now;
        return;
    }
    switch (Now)
    {
    case 5:
        Shot(TEXT("PlaytestOverlays"));
        break;
    // The real keys, through Slate and the player's input, as a player presses them.
    case 6:
        PlaytestPress(EKeys::F6);
        break;
    case 8:
        Shot(TEXT("PlaytestMenu"));
        break;
    case 9:
        // X hides both overlays, and Escape closes the menu.
        PlaytestPress(EKeys::X);
        PlaytestPress(EKeys::Escape);
        break;
    case 10:
        Shot(TEXT("PlaytestHidden"));
        break;
    case 12:
        UE_LOG(LogTemp, Display, TEXT("PlaytestHud review done: menu %s, overlays fps=%d ping=%d"),
               Hud->IsMenuOpen() ? TEXT("open") : TEXT("closed"), Hud->Overlays().bFps, Hud->Overlays().bPing);
        FPlatformMisc::RequestExit(false);
        break;
    default:
        break;
    }
}
