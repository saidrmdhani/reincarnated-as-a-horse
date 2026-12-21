#include "Features/LocalSky/LocalSkyActor.h"

#include "Camera/PlayerCameraManager.h"
#include "CanvasItem.h"
#include "Debug/DebugDrawService.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/MeadowVista/MeadowVistaActor.h"
#include "Features/Weather/ClimateDirector.h"
#include "Features/RideNaqeeb/RidingFeel.h"
#include "Features/Weather/WeatherState.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "ProceduralMeshComponent.h"

namespace
{
TAutoConsoleVariable<int32> CVarLocalSkyQuality(TEXT("localsky.Quality"), -1,
    TEXT("Sky detail on this peer, 0-3. -1 follows sg.EffectsQuality. Changes only what is drawn, never the sky or weather."));
TAutoConsoleVariable<int32> CVarLocalSkyCues(TEXT("localsky.Cues"), 0,
    TEXT("1 always shows the on-screen cues for thunder, gusts, hail, whiteout and rain, as when sound is muted."));

double LocalSkyServerTime(const UWorld* World)
{
    const auto* Game = World ? World->GetGameState() : nullptr;
    return Game ? Game->GetServerWorldTimeSeconds() : World ? World->GetTimeSeconds() : 0;
}

const TCHAR* LocalSkyJumpName(LocalSkyArt::EJump What)
{
    static const TCHAR* const Names[] = {TEXT("rain"), TEXT("storm"), TEXT("snow"), TEXT("eclipse")};
    return Names[FMath::Min<int32>(int32(What), UE_ARRAY_COUNT(Names) - 1)];
}

bool LocalSkyParseJump(const FString& Text, LocalSkyArt::EJump& Out)
{
    for (int32 I = 0; I < int32(LocalSkyArt::EJump::Count); ++I)
        if (Text.Equals(LocalSkyJumpName(LocalSkyArt::EJump(I)), ESearchCase::IgnoreCase))
        {
            Out = LocalSkyArt::EJump(I);
            return true;
        }
    return false;
}

FString LocalSkyDescribe(const localsky::State& S)
{
    const localsky::Sky& K = S.sky;
    const localsky::Conditions& C = S.conditions;
    return FString::Printf(TEXT("%s, sun %.2f deg yaw %.1f, moon %.2f deg lit %.2f, eclipse %.3f, %.1f C, %s cloud, %s, %s%s%s, wind %.2f toward %.0f, ")
                               TEXT("wet %.2f, puddles %.2f, snow %.2f, grass dry %.2f, tracks %u"),
                           UTF8_TO_TCHAR(localsky::name(K.phase)), K.sun.elevation, K.sun.yaw, K.moon.elevation, K.moonIllumination, K.eclipse,
                           S.air.temperature, UTF8_TO_TCHAR(localsky::name(C.cloud)), UTF8_TO_TCHAR(localsky::name(C.haze)),
                           UTF8_TO_TCHAR(localsky::name(C.fall)), C.thunder ? TEXT(", thunder") : TEXT(""), C.whiteout ? TEXT(", whiteout") : TEXT(""),
                           S.air.windSpeed, S.air.windHeading, S.surface.wet, S.surface.puddle, S.surface.snow, S.surface.grassDry, S.surface.trackEpoch);
}

// horse.LocalSky on any peer: a step number [fraction], rain|storm|snow|eclipse, review|physical,
// run <seconds per step>|hold (server), readout (this peer).
void LocalSkyCommand(const TArray<FString>& Args, UWorld* World)
{
    ALocalSkyState* Sky = ALocalSkyState::Find(World);
    if (!World || !Sky || Args.IsEmpty())
    {
        UE_LOG(LogTemp, Warning, TEXT("LocalSky: usage horse.LocalSky <step> [fraction] | rain | storm | snow | eclipse | review | physical | run <s> | hold | readout"));
        return;
    }
    const FString& Word = Args[0];
    if (Word.Equals(TEXT("readout"), ESearchCase::IgnoreCase))
    {
        localsky::State S;
        if (Sky->StateNow(S))
            UE_LOG(LogTemp, Display, TEXT("LocalSky readout step %d + %.3f: %s"), S.step, S.fraction, *LocalSkyDescribe(S));
        return;
    }
    const bool bServer = World->GetNetMode() != NM_Client;
    const APlayerController* PC = World->GetFirstPlayerController();
    ULocalSkyRemote* Remote = PC && PC->GetPawn() ? PC->GetPawn()->FindComponentByClass<ULocalSkyRemote>() : nullptr;
    LocalSkyArt::EJump What;
    if (LocalSkyParseJump(Word, What))
    {
        if (bServer)
            Sky->Jump(What, TEXT("console"));
        else if (Remote)
            Remote->ServerJump(uint8(What));
    }
    else if (Word.Equals(TEXT("review"), ESearchCase::IgnoreCase) || Word.Equals(TEXT("physical"), ESearchCase::IgnoreCase))
    {
        const bool bReview = Word.Equals(TEXT("review"), ESearchCase::IgnoreCase);
        if (bServer)
            Sky->SetReview(bReview);
        else if (Remote)
            Remote->ServerSetReview(bReview);
    }
    else if (Word.Equals(TEXT("run"), ESearchCase::IgnoreCase) || Word.Equals(TEXT("hold"), ESearchCase::IgnoreCase))
    {
        const float Seconds = Word.Equals(TEXT("hold"), ESearchCase::IgnoreCase) ? 0.f : Args.Num() > 1 ? FCString::Atof(*Args[1]) : 150.f;
        if (bServer)
            Sky->SetRunning(Seconds);
        else if (Remote)
            Remote->ServerSetRunning(Seconds);
    }
    else if (Word.IsNumeric())
    {
        const int32 Step = FCString::Atoi(*Word);
        const float Fraction = Args.Num() > 1 ? FCString::Atof(*Args[1]) : 0.f;
        if (bServer)
            Sky->SetClock(Step, Fraction, TEXT("console"));
        else if (Remote)
            Remote->ServerSetClock(Step, Fraction);
    }
    else
        UE_LOG(LogTemp, Warning, TEXT("LocalSky: unknown command %s"), *Word);
}

FAutoConsoleCommandWithWorldAndArgs LocalSkyConsole(TEXT("horse.LocalSky"),
    TEXT("horse.LocalSky <step> [fraction] | rain | storm | snow | eclipse | review | physical | run <seconds per step> | hold | readout"),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&LocalSkyCommand));
} // namespace

// ---------------------------------------------------------------------------------------------
// Settings

LocalSkyArt::FRequest LocalSkyArt::FromCommandLine(const TCHAR* CommandLine)
{
    FRequest R;
    FParse::Value(CommandLine, TEXT("PlanetSeed="), R.Seed);
    FParse::Value(CommandLine, TEXT("PlanetDepth="), R.Depth);
    FParse::Value(CommandLine, TEXT("PlanetStep="), R.Step);
    R.Depth = FMath::Clamp(R.Depth, 1, 5);
    R.Step = FMath::Clamp(R.Step, 61, 2000); // The sky turns only once geology has finished (60 epochs).
    FString Anchor;
    if (FParse::Value(CommandLine, TEXT("PlanetAnchor="), Anchor, false))
    {
        TArray<FString> Parts;
        Anchor.ParseIntoArray(Parts, TEXT(","));
        if (Parts.Num() == 3)
        {
            R.bHasAnchor = true;
            R.Anchor = {FMath::Clamp(FCString::Atoi(*Parts[0]), 0, 5), FMath::Clamp(FCString::Atod(*Parts[1]), -1.0, 1.0),
                        FMath::Clamp(FCString::Atod(*Parts[2]), -1.0, 1.0)};
        }
    }
    FParse::Value(CommandLine, TEXT("LocalSkyStart="), R.Start);
    FParse::Value(CommandLine, TEXT("LocalSkyFraction="), R.Fraction);
    R.Fraction = FMath::Clamp(R.Fraction, 0.f, 0.999f);
    FParse::Value(CommandLine, TEXT("LocalSkyStepSeconds="), R.StepSeconds);
    if (!LocalSkyArt::ValidStepSeconds(R.StepSeconds))
        R.StepSeconds = R.StepSeconds > 0 && FMath::IsFinite(R.StepSeconds) ? FMath::Clamp(R.StepSeconds, 1.f, 86400.f) : 150.f;
    R.bReview = FParse::Param(CommandLine, TEXT("LocalSkyReview"));
    return R;
}

localsky::Access LocalSkyArt::AccessNow()
{
    localsky::Access A;
    int32 Quality = CVarLocalSkyQuality.GetValueOnGameThread();
    if (Quality < 0)
        if (IConsoleVariable* Effects = IConsoleManager::Get().FindConsoleVariable(TEXT("sg.EffectsQuality")))
            Quality = Effects->GetInt();
    A.quality = FMath::Clamp(Quality, 0, 3);
    A.reducedMotion = Riding::ReducedMotion();
    A.muted = CVarLocalSkyCues.GetValueOnGameThread() > 0 || !FApp::CanEverRenderAudio() || FApp::GetVolumeMultiplier() <= 0.001f;
    return A;
}

bool LocalSkyArt::ValidClock(int32 BaseStep, int32 Step, float Fraction)
{
    return Step >= BaseStep && Step <= BaseStep + kMaxAhead && FMath::IsFinite(Fraction) && Fraction >= 0 && Fraction < 1;
}

bool LocalSkyArt::ValidStepSeconds(float StepSeconds)
{
    return FMath::IsFinite(StepSeconds) && (StepSeconds == 0 || (StepSeconds >= 1 && StepSeconds <= 86400));
}

void FLocalSkyClock::At(double Time, int32& OutStep, double& OutFraction) const
{
    double T = Fraction;
    if (StepSeconds > 0)
        T += FMath::Min(FMath::Max(0.0, Time - Start) / StepSeconds, 1e6); // Never past int32.
    const double Whole = FMath::FloorToDouble(T);
    OutStep = Step + int32(Whole);
    OutFraction = T - Whole;
}

// ---------------------------------------------------------------------------------------------
// Shared state

ALocalSkyState::ALocalSkyState()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    SetNetUpdateFrequency(2);
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickInterval = 0.1f;
}

void ALocalSkyState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(ALocalSkyState, Seed, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(ALocalSkyState, Depth, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(ALocalSkyState, BaseStep, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(ALocalSkyState, Face, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(ALocalSkyState, U, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(ALocalSkyState, V, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(ALocalSkyState, WorldDigest, COND_InitialOnly);
    DOREPLIFETIME(ALocalSkyState, Clock);
    DOREPLIFETIME(ALocalSkyState, ClockDigest);
    DOREPLIFETIME(ALocalSkyState, HistoryDigest);
    DOREPLIFETIME(ALocalSkyState, DigestSerial);
    DOREPLIFETIME(ALocalSkyState, Refusals);
}

ALocalSkyState* ALocalSkyState::Find(const UWorld* World)
{
    if (!World)
        return nullptr;
    TActorIterator<ALocalSkyState> It(const_cast<UWorld*>(World));
    return It ? *It : nullptr;
}

void ALocalSkyState::Configure(const LocalSkyArt::FRequest& Request)
{
    Seed = Request.Seed;
    Depth = Request.Depth;
    BaseStep = Request.Step;
    // Simulated once at startup, before the actor first replicates, because the place and the
    // digest go out in the initial bunch (as PlanetGround does).
    const double Begin = FPlatformTime::Seconds();
    Snap = planetground::simulate(Seed, Depth, BaseStep);
    WorldDigest = uint64(planetground::digest(Snap));
    planetground::Anchor Anchor = Request.bHasAnchor ? Request.Anchor : planetground::temperate(Snap);
    int32 Start = BaseStep;
    float Fraction = Request.Fraction;
    LocalSkyArt::EJump StartJump = LocalSkyArt::EJump::Count;
    if (Request.Start.IsNumeric())
        Start = FMath::Clamp(FCString::Atoi(*Request.Start), BaseStep, BaseStep + LocalSkyArt::kMaxAhead);
    else if (!Request.Start.IsEmpty() && !LocalSkyParseJump(Request.Start, StartJump))
        UE_LOG(LogTemp, Warning, TEXT("LocalSky: unknown -LocalSkyStart=%s; starting at the snapshot"), *Request.Start);
    if (StartJump == LocalSkyArt::EJump::Eclipse)
    {
        // Without a chosen place, stand under the shadow of the next eclipse.
        const localsky::Eclipse E = localsky::findEclipse(*Snap.world, 160);
        if (E.step >= 0)
        {
            Start = E.step;
            Fraction = float(E.fraction);
            if (!Request.bHasAnchor)
                Anchor = E.under;
        }
    }
    Face = uint8(Anchor.face);
    U = Anchor.u;
    V = Anchor.v;
    Tracker = MakeUnique<localsky::Tracker>(*Snap.world, Place());
    Clock.Step = Start;
    Clock.Fraction = Fraction;
    Clock.StepSeconds = Request.StepSeconds;
    Clock.bReview = Request.bReview;
    Clock.Serial = 1;
    if (StartJump != LocalSkyArt::EJump::Count && StartJump != LocalSkyArt::EJump::Eclipse)
        Jump(StartJump, TEXT("command line")); // Searches forward from the start and sets the clock.
    UE_LOG(LogTemp, Display, TEXT("LocalSky configured seed %u depth %d snapshot %d at face %d u %.7f v %.7f, clock %d + %.3f, %.0f s per step%s, in %.0f ms"),
           Seed, Depth, BaseStep, int32(Face), U, V, Clock.Step, Clock.Fraction, Clock.StepSeconds, Clock.bReview ? TEXT(", review") : TEXT(""),
           (FPlatformTime::Seconds() - Begin) * 1000);
}

void ALocalSkyState::BeginPlay()
{
    Super::BeginPlay();
    SimulationStart = FPlatformTime::Seconds();
    if (HasAuthority())
    {
        Clock.Start = LocalSkyServerTime(GetWorld());
        if (Snap.world)
            Install(MoveTemp(Snap), 0);
        return;
    }
    if (WorldDigest != 0)
    {
        // A client simulates the same snapshot on a background task, as PlanetGround does.
        const uint32 S = Seed;
        const int32 D = Depth, T = BaseStep;
        Simulation = UE::Tasks::Launch(
            UE_SOURCE_LOCATION, [S, D, T] { return planetground::simulate(S, D, T); }, UE::Tasks::ETaskPriority::BackgroundNormal);
    }
}

void ALocalSkyState::Install(planetground::Snapshot InSnap, double Seconds)
{
    const uint64 Mine = uint64(planetground::digest(InSnap));
    const bool bClient = GetNetMode() == NM_Client;
    UE_LOG(LogTemp, Display, TEXT("LocalSky snapshot seed %u depth %d step %d world %016llx in %.0f ms on %s"), Seed, Depth, BaseStep, Mine, Seconds * 1000,
           bClient ? TEXT("client") : TEXT("server"));
    if (bClient && Mine != WorldDigest)
    {
        bDesynced = true;
        UE_LOG(LogTemp, Error, TEXT("LocalSky desync: this client simulated world %016llx but the server has %016llx. The local sky stays off here."),
               Mine, WorldDigest);
        return;
    }
    Snap = MoveTemp(InSnap);
    if (!Tracker)
        Tracker = MakeUnique<localsky::Tracker>(*Snap.world, Place());
}

bool ALocalSkyState::Catch(int32 Target, int32 Budget)
{
    if (!Tracker)
        return false;
    // Never rewind: the history keeps every step from the snapshot, so an earlier clock reads it.
    return Tracker->step() >= Target || Tracker->advanceTo(Target, Budget);
}

bool ALocalSkyState::IsReady() const
{
    if (!Tracker || bDesynced)
        return false;
    int32 Step;
    double Fraction;
    ClockNow(Step, Fraction);
    return Tracker->orbitAt(Step + 1) != nullptr && Tracker->orbitAt(Clock.Step + 1) != nullptr;
}

bool ALocalSkyState::StateNow(localsky::State& Out) const
{
    if (!Tracker || bDesynced)
        return false;
    int32 Step;
    double Fraction;
    ClockNow(Step, Fraction);
    return Tracker->stateAt(Step, Fraction, Out);
}

bool ALocalSkyState::StateAtClock(localsky::State& Out) const
{
    return Tracker && !bDesynced && Tracker->stateAt(Clock.Step, Clock.Fraction, Out);
}

void ALocalSkyState::ClockNow(int32& Step, double& Fraction) const
{
    Clock.At(LocalSkyServerTime(GetWorld()), Step, Fraction);
    if (Step >= BaseStep + LocalSkyArt::kMaxAhead)
    {
        Step = BaseStep + LocalSkyArt::kMaxAhead;
        Fraction = 0;
    }
}

void ALocalSkyState::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!Tracker)
    {
        if (!HasAuthority() && !Simulation.IsValid() && WorldDigest != 0 && !bDesynced)
        {
            // The initial bunch arrived after BeginPlay.
            const uint32 S = Seed;
            const int32 D = Depth, T = BaseStep;
            Simulation = UE::Tasks::Launch(
                UE_SOURCE_LOCATION, [S, D, T] { return planetground::simulate(S, D, T); }, UE::Tasks::ETaskPriority::BackgroundNormal);
        }
        if (Simulation.IsValid() && Simulation.IsCompleted())
        {
            planetground::Snapshot Done = Simulation.GetResult();
            Simulation = {};
            Install(MoveTemp(Done), FPlatformTime::Seconds() - SimulationStart);
        }
        return;
    }
    int32 Step;
    double Fraction;
    ClockNow(Step, Fraction);
    // Each step ticks the whole planet (a few milliseconds at depth 4), so catching up is bounded.
    Catch(FMath::Max(Step, Clock.Step) + 1, 8);
    if (HasAuthority())
        Publish();
    Announce();
}

void ALocalSkyState::Publish()
{
    if (Published != Clock.Serial)
    {
        localsky::State S;
        if (!StateAtClock(S))
            return;
        ClockDigest = uint64(localsky::digest(S));
        HistoryDigest = uint64(Tracker->history().digest(Clock.Step));
        DigestSerial = Clock.Serial;
        Published = Clock.Serial;
        ApplyWeather(Clock.Serial == SettleSerial);
        ForceNetUpdate();
        return;
    }
    WeatherCheck -= GetActorTickInterval();
    if (WeatherCheck <= 0)
    {
        WeatherCheck = 1;
        ApplyWeather(false);
    }
}

void ALocalSkyState::ApplyWeather(bool bSettle)
{
    AWeatherState* Shared = AWeatherState::Find(GetWorld());
    localsky::State S;
    if (!Shared || !StateNow(S))
        return;
    localsky::Access Server;
    Server.review = Clock.bReview;
    const localsky::View View = localsky::present(S, Server);
    const uint8 Preset = uint8(View.preset);
    if (Preset == LastPreset && !bSettle)
        return;
    LastPreset = Preset;
    if (bSettle)
    {
        // A new clock (start, set or jump) shows its weather at once, including to late joiners,
        // who rebuild Weather's ground from the cue alone.
        Shared->Cue.From = Shared->Cue.To = Preset;
        Shared->Cue.Start = LocalSkyServerTime(GetWorld());
        Shared->Cue.Blend = 0;
        ++Shared->Cue.Serial;
        Shared->ForceNetUpdate();
        UE_LOG(LogTemp, Display, TEXT("LocalSky weather settled in %s"), UTF8_TO_TCHAR(localsky::name(View.preset)));
    }
    else
        Shared->SetPreset(Weather::EPreset(Preset), float(View.blendSeconds));
}

void ALocalSkyState::Announce()
{
    if (Announced == Clock.Serial)
        return;
    localsky::State S;
    if (!StateAtClock(S))
        return;
    const uint64 Digest = uint64(localsky::digest(S));
    const uint64 History = uint64(Tracker->history().digest(Clock.Step));
    const bool bClient = GetNetMode() == NM_Client;
    // A client waits until the server's digests for this clock have arrived, then compares.
    if (bClient && DigestSerial != Clock.Serial)
        return;
    Announced = Clock.Serial;
    if (bClient && (Digest != ClockDigest || History != HistoryDigest))
        UE_LOG(LogTemp, Error, TEXT("LocalSky desync at serial %d: state %016llx history %016llx here, %016llx and %016llx on the server"), Clock.Serial,
               Digest, History, ClockDigest, HistoryDigest);
    UE_LOG(LogTemp, Display, TEXT("LocalSky state serial %d step %d + %.4f digest %016llx history %016llx preset %s%s on %s: %s"), Clock.Serial, Clock.Step,
           Clock.Fraction, Digest, History, UTF8_TO_TCHAR(localsky::name(S.conditions.preset)), Clock.bReview ? TEXT(" (review)") : TEXT(""),
           bClient ? TEXT("client") : TEXT("server"), *LocalSkyDescribe(S));
}

bool ALocalSkyState::SetClock(int32 Step, float Fraction, const TCHAR* Who)
{
    if (!LocalSkyArt::ValidClock(BaseStep, Step, Fraction))
    {
        ++Refusals;
        ForceNetUpdate();
        UE_LOG(LogTemp, Warning, TEXT("LocalSky refused clock %d + %f from %s: steps %d..%d and fractions 0..1 only"), Step, Fraction, Who, BaseStep,
               BaseStep + LocalSkyArt::kMaxAhead);
        return false;
    }
    Clock.Step = Step;
    Clock.Fraction = Fraction;
    Clock.Start = LocalSkyServerTime(GetWorld());
    ++Clock.Serial;
    SettleSerial = Clock.Serial;
    ClockDigest = 0;
    HistoryDigest = 0;
    ForceNetUpdate();
    UE_LOG(LogTemp, Display, TEXT("LocalSky clock set to %d + %.3f by %s"), Step, Fraction, Who);
    return true;
}

bool ALocalSkyState::Jump(LocalSkyArt::EJump What, const TCHAR* Who)
{
    if (!Tracker || uint8(What) >= uint8(LocalSkyArt::EJump::Count))
    {
        ++Refusals;
        ForceNetUpdate();
        UE_LOG(LogTemp, Warning, TEXT("LocalSky refused jump %d from %s"), int32(What), Who);
        return false;
    }
    int32 Now;
    double Fraction;
    ClockNow(Now, Fraction);
    const int32 Span = FMath::Min(200, BaseStep + LocalSkyArt::kMaxAhead - Now - 1);
    int32 Found = -1;
    float FoundFraction = 0.5f;
    switch (What)
    {
    case LocalSkyArt::EJump::Rain:
        Found = localsky::findStep(*Tracker, Now + 1, Span, [](const localsky::Record& R) { return localsky::showers(R.conditions.fall); });
        break;
    case LocalSkyArt::EJump::Storm:
        Found = localsky::findStep(*Tracker, Now + 1, Span, [](const localsky::Record& R) { return R.conditions.preset == localsky::Preset::Storm; });
        break;
    case LocalSkyArt::EJump::Snow:
        Found = localsky::findStep(*Tracker, Now + 1, Span, [](const localsky::Record& R) { return localsky::snowing(R.conditions.fall); });
        break;
    default:
        if (Snap.world)
        {
            // The next alignment, seen from the planet's centre. Its shadow falls elsewhere unless
            // the place was chosen under it (-LocalSkyStart=eclipse without -PlanetAnchor).
            // The shared tracker usually stands at Now + 1 already; replay only if it ran ahead.
            TUniquePtr<localsky::Tracker> Fresh;
            localsky::Tracker* From = Tracker.Get();
            if (From->step() > Now + 1)
            {
                Fresh = MakeUnique<localsky::Tracker>(*Snap.world, Place());
                From = Fresh.Get();
            }
            From->advanceTo(Now + 1);
            const localsky::Eclipse E = localsky::findEclipse(From->world(), FMath::Max(Span, 1));
            Found = E.step;
            FoundFraction = float(E.fraction);
        }
        break;
    }
    if (Found < 0 || !SetClock(Found, FoundFraction, Who))
    {
        if (Found < 0)
        {
            ++Refusals;
            ForceNetUpdate();
            UE_LOG(LogTemp, Warning, TEXT("LocalSky found no %s within %d steps of %d for %s"), LocalSkyJumpName(What), Span, Now, Who);
        }
        return false;
    }
    UE_LOG(LogTemp, Display, TEXT("LocalSky jumped to %s at step %d + %.3f"), LocalSkyJumpName(What), Found, FoundFraction);
    return true;
}

bool ALocalSkyState::RiderMayJump()
{
    const double Now = FPlatformTime::Seconds();
    if (Now < NextRiderJump)
    {
        ++Refusals;
        ForceNetUpdate();
        UE_LOG(LogTemp, Warning, TEXT("LocalSky refused a jump from a rider: %.1f s until the next"), NextRiderJump - Now);
        return false;
    }
    NextRiderJump = Now + LocalSkyArt::kJumpCooldownSeconds;
    return true;
}

void ALocalSkyState::SetReview(bool bReview)
{
    // Keep time flowing from where it is: only the presentation changes.
    int32 Step;
    double Fraction;
    ClockNow(Step, Fraction);
    Clock.Step = Step;
    Clock.Fraction = float(Fraction);
    Clock.Start = LocalSkyServerTime(GetWorld());
    Clock.bReview = bReview;
    ++Clock.Serial;
    ClockDigest = 0;
    HistoryDigest = 0;
    ForceNetUpdate();
    UE_LOG(LogTemp, Display, TEXT("LocalSky %s preset at step %d + %.3f"), bReview ? TEXT("review") : TEXT("physical"), Clock.Step, Clock.Fraction);
}

void ALocalSkyState::SetRunning(float StepSeconds)
{
    int32 Step;
    double Fraction;
    ClockNow(Step, Fraction);
    Clock.Step = Step;
    Clock.Fraction = float(Fraction);
    Clock.Start = LocalSkyServerTime(GetWorld());
    Clock.StepSeconds = LocalSkyArt::ValidStepSeconds(StepSeconds) ? StepSeconds : FMath::Clamp(StepSeconds, 1.f, 86400.f);
    ++Clock.Serial;
    ClockDigest = 0;
    HistoryDigest = 0;
    ForceNetUpdate();
    UE_LOG(LogTemp, Display, TEXT("LocalSky clock %s at step %d + %.3f"), Clock.StepSeconds > 0 ? TEXT("running") : TEXT("held"), Clock.Step, Clock.Fraction);
}

void ULocalSkyRemote::ServerSetClock_Implementation(int32 Step, float Fraction)
{
    if (ALocalSkyState* Sky = ALocalSkyState::Find(GetWorld()))
        Sky->SetClock(Step, Fraction, TEXT("a rider"));
}

void ULocalSkyRemote::ServerJump_Implementation(uint8 What)
{
    if (ALocalSkyState* Sky = ALocalSkyState::Find(GetWorld()))
        if (Sky->RiderMayJump())
            Sky->Jump(LocalSkyArt::EJump(What), TEXT("a rider"));
}

void ULocalSkyRemote::ServerSetRunning_Implementation(float StepSeconds)
{
    if (ALocalSkyState* Sky = ALocalSkyState::Find(GetWorld()))
    {
        if (!LocalSkyArt::ValidStepSeconds(StepSeconds))
        {
            ++Sky->Refusals;
            Sky->ForceNetUpdate();
            UE_LOG(LogTemp, Warning, TEXT("LocalSky refused %f seconds per step from a rider"), StepSeconds);
            return;
        }
        Sky->SetRunning(StepSeconds);
    }
}

void ULocalSkyRemote::ServerSetReview_Implementation(bool bReview)
{
    if (ALocalSkyState* Sky = ALocalSkyState::Find(GetWorld()))
        Sky->SetReview(bReview);
}

// ---------------------------------------------------------------------------------------------
// The sky over the rider (rendered peers)

namespace
{
constexpr double LocalSkyRadius = 180000; // 1.8 km: beyond the backdrop, inside the far fog.
constexpr double LocalSkyBodyScale = 2.5; // Discs drawn larger than life so a phase reads at play size.

FVector LocalSkyWorld(const localsky::Frame& F, const planet::V& D)
{
    return FVector(D.dot(F.alongX), D.dot(F.alongY), D.dot(F.up));
}

// Two vectors across a direction, for building discs that face the eye.
void LocalSkyAcross(const FVector& Dir, FVector& A, FVector& B)
{
    A = FVector::CrossProduct(Dir, FMath::Abs(Dir.Z) < 0.95 ? FVector::UpVector : FVector::ForwardVector).GetSafeNormal();
    B = FVector::CrossProduct(Dir, A);
}

// Sky triangles are seen from inside and from any side: add every triangle in both windings.
void LocalSkyBothSides(TArray<int32>& T)
{
    const int32 Num = T.Num();
    for (int32 I = 0; I < Num; I += 3)
        T.Append({T[I], T[I + 2], T[I + 1]});
}

void LocalSkyDisc(TArray<FVector>& V, TArray<int32>& T, const FVector& Centre, const FVector& A, const FVector& B, double Radius, int32 Segments)
{
    const int32 Base = V.Num();
    V.Add(Centre);
    for (int32 I = 0; I < Segments; ++I)
    {
        const double Angle = 2 * UE_DOUBLE_PI * I / Segments;
        V.Add(Centre + (A * FMath::Cos(Angle) + B * FMath::Sin(Angle)) * Radius);
    }
    for (int32 I = 0; I < Segments; ++I)
        T.Append({Base, Base + 1 + (I + 1) % Segments, Base + 1 + I});
}
} // namespace

ALocalSkyDome::ALocalSkyDome()
{
    bReplicates = false;
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PrePhysics; // The director may read the inputs a frame late; they move slowly.
    auto Make = [&](const TCHAR* Name) {
        auto* Mesh = CreateDefaultSubobject<UProceduralMeshComponent>(Name);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetCastShadow(false);
        Mesh->bAffectDistanceFieldLighting = false;
        Mesh->SetMobility(EComponentMobility::Movable);
        return Mesh;
    };
    USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
    SetRootComponent(Root);
    Stars = Make(TEXT("Stars"));
    Moon = Make(TEXT("Bodies"));
    Corona = Make(TEXT("Corona"));
    Clouds = Make(TEXT("Clouds"));
    for (UProceduralMeshComponent* Mesh : {Stars.Get(), Moon.Get(), Corona.Get(), Clouds.Get()})
    {
        Mesh->SetupAttachment(Root);
        Mesh->SetUsingAbsoluteRotation(true);
    }
}

UMaterialInstanceDynamic* ALocalSkyDome::Tint(const FLinearColor& Color)
{
    static const TCHAR* Path = TEXT("/Engine/EngineDebugMaterials/M_SimpleUnlitTranslucent.M_SimpleUnlitTranslucent");
    UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, Path);
    UMaterialInstanceDynamic* M = Base ? UMaterialInstanceDynamic::Create(Base, this) : nullptr;
    if (M)
    {
        M->SetVectorParameterValue(TEXT("Color"), Color);
        Tints.Add(M);
    }
    return M;
}

void ALocalSkyDome::BuildStars(int32 Count)
{
    BuiltStars = Count;
    // Stars are fixed in the inertial frame; the component turns with the planet. Three magnitudes,
    // each its own section so their brightness can fade with twilight, cloud and moonlight.
    TArray<FVector> V[3];
    TArray<int32> T[3];
    for (int32 I = 0; I < Count; ++I)
    {
        auto U = [&](uint32 Channel) { return genfield::unit(genfield::mix(genfield::mix(uint64(I) * 0x9e3779b97f4a7c15ull) ^ Channel)); };
        const double Z = U(1) * 2 - 1, Angle = U(2) * 2 * UE_DOUBLE_PI, R = FMath::Sqrt(FMath::Max(0.0, 1 - Z * Z));
        FVector Dir(R * FMath::Cos(Angle), R * FMath::Sin(Angle), bMirror ? -Z : Z);
        const int32 Mag = U(3) < 0.08 ? 0 : U(3) < 0.35 ? 1 : 2;
        FVector A, B;
        LocalSkyAcross(Dir, A, B);
        const double Size = LocalSkyRadius * FMath::DegreesToRadians(Mag == 0 ? 0.16 : Mag == 1 ? 0.11 : 0.07);
        const FVector C = Dir * LocalSkyRadius;
        const int32 Base = V[Mag].Num();
        V[Mag].Append({C + A * Size, C - A * Size * 0.5 + B * Size * 0.87, C - A * Size * 0.5 - B * Size * 0.87});
        T[Mag].Append({Base, Base + 2, Base + 1});
    }
    Stars->ClearAllMeshSections();
    while (StarTints.Num() < 3)
        StarTints.Add(Tint(FLinearColor::White));
    for (int32 Mag = 0; Mag < 3; ++Mag)
    {
        LocalSkyBothSides(T[Mag]);
        Stars->CreateMeshSection_LinearColor(Mag, V[Mag], T[Mag], {}, {}, {}, {}, false);
        Stars->SetMaterial(Mag, StarTints[Mag]);
    }
}

void ALocalSkyDome::BuildClouds(const localsky::State& State, int32 Puffs)
{
    // Low-poly puffs: squashed icosahedra with flat-shaded vertex colour, lit by the real sun.
    const localsky::Conditions& C = State.conditions;
    const double Cover = State.air.cloud;
    const int32 Count = C.cloud == localsky::Cloud::Clear ? 0 : FMath::Max(2, int32(Puffs * FMath::Clamp(Cover, 0.2, 1.0)));
    TArray<FVector> V;
    TArray<int32> T;
    TArray<FVector> N;
    TArray<FLinearColor> Col;
    static const FVector Ico[] = {{-1, 1.618, 0}, {1, 1.618, 0}, {-1, -1.618, 0}, {1, -1.618, 0}, {0, -1, 1.618}, {0, 1, 1.618},
                                  {0, -1, -1.618}, {0, 1, -1.618}, {1.618, 0, -1}, {1.618, 0, 1}, {-1.618, 0, -1}, {-1.618, 0, 1}};
    static const int32 Faces[][3] = {{0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
                                     {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8}, {3, 8, 9}, {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1}};
    auto Puff = [&](const FVector& At, const FVector& Scale, const FLinearColor& Top, const FLinearColor& Base) {
        for (const auto& F : Faces)
        {
            const FVector P0 = At + Ico[F[0]] * Scale, P1 = At + Ico[F[1]] * Scale, P2 = At + Ico[F[2]] * Scale;
            // Flat facets: one outward normal per face, whatever the winding.
            FVector Normal = FVector::CrossProduct(P1 - P0, P2 - P0).GetSafeNormal();
            if (FVector::DotProduct(Normal, (P0 + P1 + P2) / 3 - At) < 0)
                Normal = -Normal;
            const FLinearColor Shade = FMath::Lerp(Base, Top, float(FMath::Clamp(((P0 + P1 + P2) / 3 - At).Z / (Scale.Z * 1.6) * 0.5 + 0.5, 0.0, 1.0)));
            for (int32 Side = 0; Side < 2; ++Side)
            {
                const int32 I = V.Num();
                V.Append({P0, P1, P2});
                const FVector Facing = Side ? -Normal : Normal;
                N.Append({Facing, Facing, Facing});
                Col.Append({Shade, Shade, Shade});
                T.Append(Side ? TArray<int32>{I, I + 2, I + 1} : TArray<int32>{I, I + 1, I + 2});
            }
        }
    };
    const double Grey = FMath::Clamp(1.0 - 0.45 * Cover - 0.25 * State.air.storm * (C.cloud == localsky::Cloud::Thunderhead), 0.3, 1.0);
    const FLinearColor White(Grey, Grey, Grey * 1.02), Under(Grey * 0.62, Grey * 0.64, Grey * 0.7);
    for (int32 I = 0; I < Count; ++I)
    {
        auto U = [&](uint32 Channel) { return genfield::unit(genfield::mix(genfield::mix(uint64(I + 1) * 0xd1b54a32d192ed03ull) ^ Channel)); };
        const double Angle = U(1) * 2 * UE_DOUBLE_PI, Dist = 90000 + U(2) * 50000;
        const FVector Ground(FMath::Cos(Angle) * Dist, FMath::Sin(Angle) * Dist, 0);
        switch (C.cloud)
        {
        case localsky::Cloud::FairWeather:
            Puff(Ground + FVector(0, 0, 22000 + U(3) * 8000), FVector(4000 + U(4) * 3000, 4000 + U(5) * 3000, 1800), White, Under);
            break;
        case localsky::Cloud::LowStratus:
            Puff(Ground + FVector(0, 0, 12000 + U(3) * 3000), FVector(14000, 14000, 900), Under, Under * 0.9f);
            break;
        case localsky::Cloud::LayeredBank:
            Puff(Ground + FVector(0, 0, I % 2 ? 26000 : 15000), FVector(16000, 12000, 1100), White * 0.9f, Under * 0.8f);
            break;
        case localsky::Cloud::Thunderhead:
            if (I < 3)
            {
                // Towers upwind, with an anvil.
                const double Up = FMath::DegreesToRadians(State.air.windHeading + 180 + (I - 1) * 18.0);
                const FVector Far(FMath::Cos(Up) * 160000, FMath::Sin(Up) * 160000, 0);
                Puff(Far + FVector(0, 0, 30000), FVector(9000, 9000, 26000), White, Under * 0.7f);
                Puff(Far + FVector(0, 0, 62000), FVector(22000, 16000, 3500), White, White * 0.85f);
            }
            else
                Puff(Ground + FVector(0, 0, 16000), FVector(12000, 10000, 1500), Under, Under * 0.75f);
            break;
        default:
            break;
        }
    }
    Clouds->ClearAllMeshSections();
    if (!V.IsEmpty())
    {
        Clouds->CreateMeshSection_LinearColor(0, V, T, N, {}, Col, {}, false);
        if (UMaterialInterface* Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial")))
            Clouds->SetMaterial(0, Paint);
    }
}

void ALocalSkyDome::PlaceMoon(const localsky::State& State, const FVector& Eye)
{
    // The moon as a faceted hemisphere facing the eye: each facet is lit or dark by the real sun
    // direction, so the phase and its terminator follow the simulation. Planets are small discs.
    const localsky::Frame F = localsky::frame(ALocalSkyState::Find(GetWorld())->Place());
    const localsky::Sky& K = State.sky;
    const FVector MoonDir = LocalSkyWorld(F, K.moon.dir), SunDir = LocalSkyWorld(F, K.sun.dir);
    const double Night = 1 - FMath::Clamp((K.sun.elevation + 6) / 10, 0.0, 1.0);
    // Rebuild only when the moon or sun has moved visibly (a tenth of a degree), or always while
    // the moon crosses the sun; otherwise only the tints change.
    const double Moved = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(MoonDir, BuiltMoonDir), -1.0, 1.0)));
    const double Turned = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(SunDir, BuiltSunDir), -1.0, 1.0)));
    const bool bRebuild = Moved > 0.1 || Turned > 0.5 || K.eclipse > 0 || BuiltMoonSegments != View.moonSegments || bBuiltNight != (Night > 0.2);
    if (bRebuild)
    {
        BuiltMoonDir = MoonDir;
        BuiltSunDir = SunDir;
        BuiltMoonSegments = View.moonSegments;
        bBuiltNight = Night > 0.2;
    }
    TArray<FVector> Lit, Dark, Bodies;
    TArray<int32> LitT, DarkT, BodiesT;
    const int32 Seg = FMath::Max(8, View.moonSegments);
    const bool bMoonUp = K.moon.elevation > -2;
    if (bMoonUp && bRebuild)
    {
        FVector A, B;
        LocalSkyAcross(MoonDir, A, B);
        const double R = LocalSkyRadius * FMath::DegreesToRadians(K.moon.radius) * (K.eclipse > 0 ? 1.0 : LocalSkyBodyScale);
        const FVector Centre = MoonDir * LocalSkyRadius;
        const int32 Rings = FMath::Max(3, Seg / 4);
        for (int32 Ring = 0; Ring < Rings; ++Ring)
            for (int32 I = 0; I < Seg; ++I)
            {
                auto P = [&](int32 Rg, int32 J) {
                    const double Polar = UE_DOUBLE_PI / 2 * Rg / Rings, Az = 2 * UE_DOUBLE_PI * J / Seg;
                    // Unit normal on the hemisphere facing the eye (-MoonDir).
                    return (-MoonDir * FMath::Cos(Polar) + (A * FMath::Cos(Az) + B * FMath::Sin(Az)) * FMath::Sin(Polar));
                };
                const FVector N0 = P(Ring, I), N1 = P(Ring + 1, I), N2 = P(Ring + 1, I + 1), N3 = P(Ring, I + 1);
                const bool bLit = FVector::DotProduct((N0 + N1 + N2 + N3).GetSafeNormal(), SunDir) > 0;
                TArray<FVector>& Out = bLit ? Lit : Dark;
                TArray<int32>& OutT = bLit ? LitT : DarkT;
                const int32 Base = Out.Num();
                // Each facet keeps the hemisphere's normal for lighting but lies flat on the disc
                // that faces the eye.
                for (const FVector& N : {N0, N1, N2, N3})
                    Out.Add(Centre + (N - MoonDir * FVector::DotProduct(N, MoonDir)) * R);
                OutT.Append({Base, Base + 1, Base + 2, Base, Base + 2, Base + 3});
            }
    }
    // Nearby bodies, brightest first, only once it is dark enough.
    if (Night > 0.2 && bRebuild)
        for (const localsky::Nearby& Body : K.nearby)
            if (Body.disc.elevation > 0 && Body.brightness > 0.2)
            {
                const FVector Dir = LocalSkyWorld(F, Body.disc.dir);
                FVector A, B;
                LocalSkyAcross(Dir, A, B);
                const double Deg = FMath::Max(0.12, Body.disc.radius * 40) * (0.6 + 0.6 * Body.brightness);
                LocalSkyDisc(Bodies, BodiesT, Dir * LocalSkyRadius, A, B, LocalSkyRadius * FMath::DegreesToRadians(Deg), 6);
            }
    if (BodyTints.Num() < 4 || !BodyTints[0] || !BodyTints[1] || !BodyTints[2])
        return;
    if (bRebuild)
        Moon->ClearAllMeshSections();
    int32 Section = 0;
    for (auto [Verts, Tris, Material] : {TTuple<TArray<FVector>*, TArray<int32>*, UMaterialInstanceDynamic*>{&Lit, &LitT, BodyTints[0]},
                                         {&Dark, &DarkT, BodyTints[1]}, {&Bodies, &BodiesT, BodyTints[2]}})
        if (!Verts->IsEmpty())
        {
            LocalSkyBothSides(*Tris);
            Moon->CreateMeshSection_LinearColor(Section, *Verts, *Tris, {}, {}, {}, {}, false);
            Moon->SetMaterial(Section++, Material);
        }
    // The lit side glows at night and pales by day; the dark side hides the sun in an eclipse.
    const double Cloud = 1 - State.air.cloud * 0.8;
    BodyTints[0]->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.93f, 0.92f, 0.85f, float((0.25 + 0.75 * Night) * Cloud)));
    BodyTints[1]->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.06f, 0.07f, 0.1f, float(K.eclipse > 0 ? 1.0 : 0.35 * Night * Cloud)));
    BodyTints[2]->SetVectorParameterValue(TEXT("Color"), FLinearColor(1.f, 0.93f, 0.8f, float(Night * (1 - State.air.cloud * 0.9))));
}

void ALocalSkyDome::PlaceCorona(const localsky::State& State, const FVector& Eye)
{
    const localsky::Sky& K = State.sky;
    if (Corona->GetNumSections() > 0)
        Corona->ClearAllMeshSections();
    if (K.eclipse < 0.85 || BodyTints.Num() < 4 || !BodyTints[3])
        return; // Outside totality the corona stays empty without touching the render state.
    const localsky::Frame F = localsky::frame(ALocalSkyState::Find(GetWorld())->Place());
    const FVector Dir = LocalSkyWorld(F, K.sun.dir);
    FVector A, B;
    LocalSkyAcross(Dir, A, B);
    const double Inner = LocalSkyRadius * FMath::DegreesToRadians(K.sun.radius), Outer = Inner * 2.6;
    TArray<FVector> V;
    TArray<int32> T;
    const int32 Seg = 32;
    for (int32 I = 0; I < Seg; ++I)
    {
        const double Angle = 2 * UE_DOUBLE_PI * I / Seg, Ray = Outer * (0.8 + 0.4 * FMath::Abs(FMath::Sin(Angle * 3)));
        const FVector Out = A * FMath::Cos(Angle) + B * FMath::Sin(Angle);
        V.Append({Dir * LocalSkyRadius * 1.001 + Out * Inner, Dir * LocalSkyRadius * 1.001 + Out * Ray});
    }
    for (int32 I = 0; I < Seg; ++I)
    {
        const int32 A0 = 2 * I, A1 = 2 * ((I + 1) % Seg);
        T.Append({A0, A0 + 1, A1 + 1, A0, A1 + 1, A1});
    }
    LocalSkyBothSides(T);
    Corona->CreateMeshSection_LinearColor(0, V, T, {}, {}, {}, {}, false);
    Corona->SetMaterial(0, BodyTints[3]);
    BodyTints[3]->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.95f, 0.97f, 1.f, float(FMath::Clamp((K.eclipse - 0.85) / 0.15, 0.0, 1.0) * 0.7)));
}

void ALocalSkyDome::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    UWorld* World = GetWorld();
    ALocalSkyState* Sky = ALocalSkyState::Find(World);
    localsky::State S;
    if (!Sky || Sky->IsDesynced())
    {
        if (bShowing)
            Weather::SetSkyInputs(World, {});
        bShowing = false;
        SetActorHiddenInGame(true);
        return;
    }
    if (!Sky->StateNow(S))
        return; // Catching up after a jump: keep the last sky rather than flash the level's own.
    while (BodyTints.Num() < 4) // Lit moon, dark moon, planets, corona.
        BodyTints.Add(Tint(FLinearColor::White));
    localsky::Access Access = LocalSkyArt::AccessNow();
    Access.review = Sky->Clock.bReview;
    View = localsky::present(S, Access);
    bShowing = true;
    SetActorHiddenInGame(Access.review);

    // The physical sky drives Weather; the review preset hands the light back to the level.
    Weather::FSkyInputs In;
    In.bActive = !Access.review;
    In.SunElevation = float(S.sky.sun.elevation);
    In.SunYaw = float(S.sky.sun.yaw);
    In.MoonElevation = float(S.sky.moon.elevation);
    In.MoonYaw = float(S.sky.moon.yaw);
    In.MoonLight = float(S.sky.moonlight);
    In.Dimming = float(View.dimming);
    const double Heading = FMath::DegreesToRadians(View.wind.heading);
    In.WindDir = FVector2D(FMath::Cos(Heading), FMath::Sin(Heading));
    In.ExtraFog = float(View.extraFog);
    In.FogTint = FLinearColor(float(View.fogTint[0]), float(View.fogTint[1]), float(View.fogTint[2]));
    In.FogTintAmount = float(View.fogTintAmount);
    In.FogLimit = float(View.fogLimit);
    In.FlashScale = float(View.flash);
    Weather::SetSkyInputs(World, In);

    // The #69 afternoon inputs, when MeadowLight owns the sun. Where Weather's director runs it
    // already places and dims the sun from the inputs above, so MeadowLight is left alone.
    LightPush -= DeltaSeconds;
    const UClimateDirector* Director = World->GetWorldSettings() ? World->GetWorldSettings()->FindComponentByClass<UClimateDirector>() : nullptr;
    if (LightPush <= 0 && !(Director && Director->bLive))
    {
        LightPush = 0.25f;
        for (TActorIterator<AMeadowLight> It(World); It; ++It)
            It->SetPreset(View.light);
    }
    if (Access.review)
        return;

    const APlayerController* PC = World->GetFirstPlayerController();
    const FVector Eye = PC && PC->PlayerCameraManager ? PC->PlayerCameraManager->GetCameraLocation() : FVector::ZeroVector;
    SetActorLocation(Eye);

    // Stars: built once per detail level in the inertial frame, turned with the planet.
    const auto Axes = localsky::celestialAxes(Sky->Place(), S.sky.spin);
    const FVector X(Axes[0][0], Axes[0][1], Axes[0][2]), Y(Axes[1][0], Axes[1][1], Axes[1][2]);
    FVector Z(Axes[2][0], Axes[2][1], Axes[2][2]);
    const bool bNeedMirror = FVector::DotProduct(FVector::CrossProduct(X, Y), Z) < 0;
    if (BuiltStars != View.stars || bMirror != bNeedMirror)
    {
        bMirror = bNeedMirror;
        BuildStars(View.stars);
    }
    if (bMirror)
        Z = -Z;
    Stars->SetWorldRotation(FMatrix(X, Y, Z, FVector::ZeroVector).Rotator());
    const double Clear = 1 - FMath::Clamp(S.air.cloud * 1.2, 0.0, 1.0);
    const float StarAlpha = float(S.sky.stars * Clear);
    Stars->SetVisibility(StarAlpha > 0.02f);
    static const FLinearColor StarColours[] = {FLinearColor(1, 0.97f, 0.9f), FLinearColor(0.88f, 0.92f, 1), FLinearColor(0.78f, 0.82f, 0.96f)};
    for (int32 Mag = 0; Mag < StarTints.Num(); ++Mag)
        if (StarTints[Mag])
            StarTints[Mag]->SetVectorParameterValue(TEXT("Color"), FLinearColor(StarColours[Mag].R, StarColours[Mag].G, StarColours[Mag].B, StarAlpha * (1 - 0.3f * Mag)));

    PlaceMoon(S, Eye);
    PlaceCorona(S, Eye);

    // Clouds: rebuilt when the type, cover or detail changes; the ring turns with the wind.
    const uint32 Key = uint32(S.conditions.cloud) | uint32(FMath::RoundToInt(S.air.cloud * 10)) << 4 | uint32(View.cloudPuffs) << 8 |
                       uint32(FMath::RoundToInt(S.air.windHeading / 30)) << 16;
    if (Key != BuiltClouds)
    {
        BuiltClouds = Key;
        BuildClouds(S, View.cloudPuffs);
    }
    CloudTurn = FMath::Fmod(CloudTurn + float(View.cloudDrift * 100 / 110000 * DeltaSeconds), 2 * UE_PI);
    Clouds->SetWorldRotation(FRotator(0, FMath::RadiansToDegrees(CloudTurn), 0));
    Clouds->SetVisibility(true);

    if (!DrawHandle.IsValid())
        DrawHandle = UDebugDrawService::Register(TEXT("Game"), FDebugDrawDelegate::CreateUObject(this, &ALocalSkyDome::DrawCues));
}

void ALocalSkyDome::EndPlay(const EEndPlayReason::Type Reason)
{
    if (DrawHandle.IsValid())
        UDebugDrawService::Unregister(DrawHandle);
    Weather::SetSkyInputs(GetWorld(), {});
    Super::EndPlay(Reason);
}

void ALocalSkyDome::DrawCues(UCanvas* Canvas, APlayerController* PC)
{
    if (!Canvas || !bShowing || View.cues.empty() || !GEngine)
        return;
    const APlayerController* Local = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
    const double CameraYaw = Local && Local->PlayerCameraManager ? Local->PlayerCameraManager->GetCameraRotation().Yaw : 0;
    UFont* Font = GEngine->GetMediumFont();
    float Y = Canvas->ClipY * 0.06f;
    for (const localsky::Cue& Cue : View.cues)
    {
        FString Where;
        if (Cue.kind == localsky::CueKind::Thunder || Cue.kind == localsky::CueKind::Gust || Cue.kind == localsky::CueKind::Lightning ||
            Cue.kind == localsky::CueKind::Eclipse)
        {
            const double Rel = FRotator::NormalizeAxis(Cue.yaw - CameraYaw);
            Where = FMath::Abs(Rel) < 35 ? TEXT(" ahead") : FMath::Abs(Rel) > 145 ? TEXT(" behind") : Rel > 0 ? TEXT(" to the right") : TEXT(" to the left");
        }
        const FString Text = FString::Printf(TEXT("%s%s"), UTF8_TO_TCHAR(localsky::name(Cue.kind)), *Where);
        float W = 0, H = 0;
        Canvas->StrLen(Font, Text, W, H);
        const float X = (Canvas->ClipX - W) * 0.5f;
        FCanvasTileItem Back(FVector2D(X - 10, Y - 4), FVector2D(W + 20, H + 8), FLinearColor(0.02f, 0.03f, 0.05f, 0.55f + 0.3f * float(Cue.strength)));
        Back.BlendMode = SE_BLEND_Translucent;
        Canvas->DrawItem(Back);
        FCanvasTextItem Label(FVector2D(X, Y), FText::FromString(Text), Font, FLinearColor(1.f, 0.96f, 0.85f));
        Canvas->DrawItem(Label);
        Y += H + 14;
    }
}

// ---------------------------------------------------------------------------------------------
// Feature

void ULocalSkyFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() != NM_Client)
    {
        FActorSpawnParameters Params;
        Params.Name = TEXT("LocalSky");
        Params.bDeferConstruction = true;
        if (auto* Sky = World.SpawnActor<ALocalSkyState>(ALocalSkyState::StaticClass(), FTransform::Identity, Params))
        {
            Sky->Configure(LocalSkyArt::FromCommandLine(FCommandLine::Get()));
            Sky->FinishSpawning(FTransform::Identity);
        }
    }
    if (World.GetNetMode() == NM_DedicatedServer || !FApp::CanEverRender())
        return;
    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transient;
    World.SpawnActor<ALocalSkyDome>(ALocalSkyDome::StaticClass(), FTransform::Identity, Params);
}

void ULocalSkyFeature::HorseReady(AHorseRunner& Horse)
{
    AddReplicatedComponent<ULocalSkyRemote>(Horse);
}
