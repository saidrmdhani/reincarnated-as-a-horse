#include "Features/LocalSky/LocalSkyProbe.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/LocalSky/LocalSkyActor.h"
#include "Features/Weather/WeatherState.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"
#include "Pasture.h"

namespace
{
AHorseRunner* LocalSkyProbePeer(UWorld* World, const AHorseRunner& Self)
{
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (*It != &Self)
            return *It;
    return nullptr;
}

bool LocalSkyProbeRainPreset(uint8 Shown)
{
    return Shown == uint8(localsky::Preset::Rain) || Shown == uint8(localsky::Preset::Storm);
}
} // namespace

bool ULocalSkyProbe::Agrees(const ALocalSkyState& Sky, bool& bFailed)
{
    bFailed = false;
    localsky::State S;
    if (Sky.DigestSerial != Sky.Clock.Serial || !Sky.StateAtClock(S) || !Sky.GetHistory())
        return false;
    const uint64 Mine = uint64(localsky::digest(S)), History = uint64(Sky.GetHistory()->digest(Sky.Clock.Step));
    if (Mine != Sky.ClockDigest || History != Sky.HistoryDigest)
    {
        bFailed = true;
        Fail(FString::Printf(TEXT("serial %d: state %016llx history %016llx here, %016llx and %016llx on the server"), Sky.Clock.Serial, Mine, History,
                             Sky.ClockDigest, Sky.HistoryDigest));
        return false;
    }
    return true;
}

void ULocalSkyProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    StageTime += DeltaTime;
    ALocalSkyState* Sky = ALocalSkyState::Find(GetWorld());
    AHorseRunner* Peer = LocalSkyProbePeer(GetWorld(), Self);
    if (Elapsed > 150)
        return Fail(FString::Printf(TEXT("stuck at stage %d after %.0f s"), Stage, Elapsed));
    if (!Sky || !Peer || Sky->IsDesynced())
    {
        if (Elapsed > 30)
            Fail(Sky && Sky->IsDesynced() ? TEXT("this client's planet differs from the server's") : TEXT("no LocalSky state; enable LocalSky on every process"));
        return;
    }
    ULocalSkyRemote* Remote = Self.FindComponentByClass<ULocalSkyRemote>();
    const AWeatherState* Shared = AWeatherState::Find(GetWorld());
    bool bFailed = false;
    auto Next = [&] { ++Stage, StageTime = 0; };

    switch (Stage)
    {
    case 0: // Same state and history as the server, and visual quality changes only detail.
    {
        if (!Remote || !Self.GetPlayerState() || !Peer->GetPlayerState())
            return;
        bLeader = Self.GetPlayerState()->GetPlayerId() < Peer->GetPlayerState()->GetPlayerId();
        // Hold the sky so a step cannot pass between the checks.
        if (Sky->Clock.StepSeconds != 0)
        {
            if (bLeader && !bHoldAsked)
                Remote->ServerSetRunning(0), bHoldAsked = true;
            return;
        }
        if (!Agrees(*Sky, bFailed))
            return;
        localsky::State S;
        Sky->StateAtClock(S);
        IConsoleVariable* Quality = IConsoleManager::Get().FindConsoleVariable(TEXT("localsky.Quality"));
        if (!Quality)
            return Fail(TEXT("localsky.Quality is missing"));
        Quality->Set(0, ECVF_SetByCode);
        const localsky::View Low = localsky::present(S, LocalSkyArt::AccessNow());
        Quality->Set(3, ECVF_SetByCode);
        localsky::State Again;
        Sky->StateAtClock(Again);
        const localsky::View High = localsky::present(Again, LocalSkyArt::AccessNow());
        Quality->Set(-1, ECVF_SetByCode);
        if (Low.stars >= High.stars)
            return Fail(TEXT("visual quality did not change the sky's detail"));
        if (localsky::digest(Again) != Sky->ClockDigest || Low.light.sunYaw != High.light.sunYaw || Low.wind.heading != High.wind.heading ||
            Low.preset != High.preset)
            return Fail(FString::Printf(TEXT("visual quality moved the sky: sun %.3f vs %.3f, wind %.2f vs %.2f"), Low.light.sunYaw, High.light.sunYaw,
                                        Low.wind.heading, High.wind.heading));
        UE_LOG(LogTemp, Display, TEXT("LocalSkyProbe: agrees with the server at serial %d (step %d); quality 0 and 3 give the same sun %.2f and wind %.1f"),
               Sky->Clock.Serial, Sky->Clock.Step, High.light.sunYaw, High.wind.heading);
        SerialSeen = Sky->Clock.Serial;
        RefusalsBefore = Sky->Refusals;
        Next();
        return;
    }
    case 1: // A clock before the snapshot is refused, and nothing moves.
        // The leader waits five seconds at each stage so the other client is ready to watch.
        if (bLeader && StageTime > 5 && StageTime - DeltaTime <= 5)
            Remote->ServerSetClock(Sky->GetBaseStep() - 1, 0.5f);
        if (Sky->Refusals <= RefusalsBefore)
        {
            if (Sky->Clock.Serial != SerialSeen)
                return Fail(FString::Printf(TEXT("the clock moved to %d without the refusal"), Sky->Clock.Step));
            if (StageTime > 25)
                Fail(TEXT("the server never refused a clock before the snapshot"));
            return;
        }
        if (bLeader)
        {
            // Only the leader can tell its refused request apart from the jump that follows.
            if (Sky->Clock.Serial != SerialSeen)
                return Fail(FString::Printf(TEXT("the clock moved to %d after a request before the snapshot"), Sky->Clock.Step));
            if (StageTime < 9)
                return;
        }
        UE_LOG(LogTemp, Display, TEXT("LocalSkyProbe: the server refused a clock before the snapshot (%d refusal); the clock stayed at serial %d"),
               Sky->Refusals - RefusalsBefore, SerialSeen);
        Next();
        return;
    case 2: // Jump to the next rain: both see the same rain, and Weather rains.
        if (bLeader && StageTime > 5 && StageTime - DeltaTime <= 5)
            Remote->ServerJump(uint8(LocalSkyArt::EJump::Rain));
        if (Sky->Clock.Serial == SerialSeen)
        {
            if (StageTime > 30)
                Fail(TEXT("the clock never jumped to rain"));
            return;
        }
        if (!Agrees(*Sky, bFailed))
            return;
        {
            localsky::State S;
            Sky->StateAtClock(S);
            if (!localsky::showers(S.conditions.fall))
                return Fail(FString::Printf(TEXT("jumped to step %d but it is not raining there (%s)"), Sky->Clock.Step,
                                            UTF8_TO_TCHAR(localsky::name(S.conditions.fall))));
            if (!Shared || !LocalSkyProbeRainPreset(Shared->Cue.To))
            {
                if (StageTime > 30)
                    Fail(FString::Printf(TEXT("Weather never turned to rain (preset %d)"), Shared ? int32(Shared->Cue.To) : -1));
                return;
            }
            const double Now = GetWorld()->GetGameState() ? GetWorld()->GetGameState()->GetServerWorldTimeSeconds() : 0;
            if (Weather::Air(Shared->Cue.Sky(), Now).Rain <= 0.1f)
                return; // Settling.
            // Muted riders get a visual equivalent of the rain on timber.
            const localsky::Access Access = LocalSkyArt::AccessNow();
            const localsky::View View = localsky::present(S, Access);
            bool bCue = false;
            for (const localsky::Cue& C : View.cues)
                bCue |= C.kind == localsky::CueKind::RainOnTimber;
            if (Access.muted && !bCue)
                return Fail(TEXT("muted rider has no rain cue"));
            RainStep = Sky->Clock.Step;
            RainDigest = Sky->ClockDigest;
            RainHistory = Sky->GetHistory()->digest(RainStep);
            SerialSeen = Sky->Clock.Serial;
            UE_LOG(LogTemp, Display, TEXT("LocalSkyProbe: rain at step %d (%s, Weather %s, rain cue %d), same on the server"), RainStep,
                   UTF8_TO_TCHAR(localsky::name(S.conditions.fall)), Weather::Name(Weather::EPreset(Shared->Cue.To)), bCue);
            Next();
        }
        return;
    case 3: // The review preset: Weather clears, history untouched.
        if (bLeader && StageTime > 5 && StageTime - DeltaTime <= 5)
            Remote->ServerSetReview(true);
        if (Sky->Clock.Serial == SerialSeen || !Sky->Clock.bReview)
        {
            if (StageTime > 30)
                Fail(TEXT("the review preset never arrived"));
            return;
        }
        if (!Agrees(*Sky, bFailed))
            return;
        if (Sky->GetHistory()->digest(RainStep) != RainHistory || Sky->Clock.Step != RainStep)
            return Fail(TEXT("switching to the review preset changed the weather history"));
        if (!Shared || Shared->Cue.To != uint8(localsky::Preset::Clear))
        {
            if (StageTime > 30)
                Fail(TEXT("Weather did not clear for the review preset"));
            return;
        }
        UE_LOG(LogTemp, Display, TEXT("LocalSkyProbe: review preset with the same history %016llx"), RainHistory);
        SerialSeen = Sky->Clock.Serial;
        Next();
        return;
    case 4: // Back to the physical sky: the rain state returns exactly.
        if (bLeader && StageTime > 5 && StageTime - DeltaTime <= 5)
            Remote->ServerSetReview(false);
        if (Sky->Clock.Serial == SerialSeen || Sky->Clock.bReview)
        {
            if (StageTime > 30)
                Fail(TEXT("the physical sky never came back"));
            return;
        }
        if (!Agrees(*Sky, bFailed))
            return;
        if (Sky->ClockDigest != RainDigest)
            return Fail(FString::Printf(TEXT("after the review the state is %016llx, before it was %016llx"), Sky->ClockDigest, RainDigest));
        if (!Shared || !LocalSkyProbeRainPreset(Shared->Cue.To))
        {
            if (StageTime > 30)
                Fail(TEXT("Weather did not return to rain after the review"));
            return;
        }
        Pass(FString::Printf(TEXT("same sky as the server at every step; quality changed detail only; a clock before the snapshot was refused; rain at step %d ")
                                 TEXT("seen alike; review kept history %016llx and the rain returned"),
                             RainStep, RainHistory));
        return;
    default:
        return;
    }
}
