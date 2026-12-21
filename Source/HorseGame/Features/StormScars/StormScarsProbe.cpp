#include "Features/StormScars/StormScarsProbe.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/BridgeSpan/BridgeSpanActor.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/StormScars/StormScarsActor.h"
#include "Features/StormScars/StormScarsPlan.h"
#include "Features/StreamFord/StreamFordActor.h"
#include "Features/Succession/SuccessionActor.h"
#include "Features/Weather/WeatherState.h"
#include "GameFramework/PlayerState.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

#include <cmath>

namespace
{
AHorseRunner* StormScarsProbePeer(UWorld* World, const AHorseRunner& Self)
{
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (*It != &Self)
            return *It;
    return nullptr;
}

constexpr double StormScarsProbeReach = 55;

FVector2D StormScarsProbePoint(const stream::detail::P2& P) { return FVector2D(P.x, P.y); }

// Every hazard whose peak has come has had its peak applied (BridgeSpan, Succession) on the server.
bool StormScarsProbePeaksApplied(const stormscars::Ledger& L)
{
    for (const stormscars::Event& E : L.events)
        if (L.hour >= E.hour + uint32(std::ceil(stormscars::timing(E.kind).rise)) && (E.bridgeSeq == 0 || !E.vegetation))
            return false;
    return true;
}

const stormscars::Piece* StormScarsProbeSolid(const AStormScars& Scars, stormscars::Mark Mark)
{
    for (const stormscars::Piece& P : Scars.Scars())
        if (P.physical && P.mark == Mark)
            return &P;
    return nullptr;
}

FString StormScarsProbeName(const std::string& S) { return FString(UTF8_TO_TCHAR(S.c_str())); }
} // namespace

void UStormScarsProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UStormScarsProbe, Stage);
}

void UStormScarsProbe::ServerStage_Implementation(uint8 InStage) { Stage = InStage; }

void UStormScarsProbe::SetStage(uint8 InStage)
{
    Stage = InStage;
    ServerStage(InStage);
}

bool UStormScarsProbe::Ride(AHorseRunner& Self, float DeltaTime)
{
    const FVector At = Self.GetActorLocation();
    const FVector2D Here(At.X, At.Y);
    while (Next < Route.Num() && FVector2D::Distance(Here, Route[Next]) < StormScarsProbeReach)
        ++Next;
    // Blocked by something low (scree, a fallen trunk): jump it, as a rider would.
    Stuck = Self.GetVelocity().Size2D() < 60 ? Stuck + DeltaTime : 0;
    if (Stuck > 0.6f)
    {
        Self.Jump();
        Stuck = 0;
        ++Jumps;
    }
    else
        Self.StopJumping();
    if (Next >= Route.Num())
        return true;
    Self.AddMovementInput(FVector((Route[Next] - Here).GetSafeNormal(), 0));
    return false;
}

void UStormScarsProbe::RouteToApproach(const ABridgeSpanActor& Bridge, const UStreamFordFeature& Stream, int32 Home)
{
    // Upstream of the spring on this rider's bank, then along the bank to the approach.
    const bridgespan::Site& S = *Bridge.GetSite();
    const stream::Ground& G = *Stream.GetStream();
    const FVector2D End = StormScarsProbePoint(bridgespan::approachEnd(S, Bridge.GetDesign(), Home, Home == 0 ? -70 : 70));
    const auto& Spring = G.centreLine().front();
    const double Across = (End.X - G.fordX()) * G.acrossX() + (End.Y - G.fordY()) * G.acrossY();
    Route = {FVector2D(Spring.x - G.downX() * 400 + G.acrossX() * Across, Spring.y - G.downY() * 400 + G.acrossY() * Across), End};
    Next = 0;
}

bool UStormScarsProbe::TraceHits(const AHorseRunner& Self, const AActor* Actor, double X, double Y, double Top, const TCHAR* Prefix) const
{
    FHitResult Hit;
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(StormScarsProbe), false, &Self);
    const FVector From(X, Y, Top);
    if (!GetWorld()->LineTraceSingleByChannel(Hit, From, From - FVector(0, 0, 500), ECC_Visibility, Query))
        return false;
    return Hit.GetActor() == Actor && Hit.GetComponent() && Hit.GetComponent()->GetName().StartsWith(Prefix);
}

void UStormScarsProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    // Tools/test-server.sh gives up 90 s after launch, boot and field generation included.
    if (Elapsed > 72)
        return Fail(FString::Printf(TEXT("timed out at step %d (stage %d), at (%.0f, %.0f), waypoint %d of %d, %d jumps"), Index, int32(Stage),
                                    Self.GetActorLocation().X, Self.GetActorLocation().Y, Next, Route.Num(), Jumps));
    const AStormScars* Scars = AStormScars::Find(GetWorld());
    if (!Scars || !Scars->IsReady())
    {
        if (Elapsed > 40)
            Fail(TEXT("StormScars never became ready on this client (needs GenerationField and StormScars, plus StreamFord and BridgeSpan on 3x2 "
                      "or Succession on 6x1)"));
        return;
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("StormScarsProbeLate")))
        return DriveLate(Self, *Scars, DeltaTime);
    if (FParse::Param(FCommandLine::Get(), TEXT("StormScarsProbeGrowth")))
        return DriveGrowth(Self, *Scars, DeltaTime);
    DriveWater(Self, *Scars, DeltaTime);
}

FString UStormScarsProbe::ExtraChecks(int32 Step, const AHorseRunner& Self, const AStormScars& Scars) const
{
    const UStormScarsRider* Rider = Self.FindComponentByClass<UStormScarsRider>();
    const ABridgeSpanActor* Bridge = ABridgeSpanActor::Find(GetWorld());
    switch (Step)
    {
    case 0:
    {
        // The rider's own answers: off the field, the flood, the same flood again, the clock.
        if (bFirst)
        {
            const uint8 Want[] = {uint8(stormscars::Verdict::OutsideField), uint8(stormscars::Verdict::Accepted),
                                  uint8(stormscars::Verdict::AlreadyActive), uint8(stormscars::Verdict::Accepted)};
            for (int32 I = 0; I < 4; ++I)
                if (Rider->Answers[AnswersBefore + I] != Want[I])
                    return FString::Printf(TEXT("answer %d was %s, expected %s"), I,
                                           UTF8_TO_TCHAR(stormscars::verdictName(stormscars::Verdict(Rider->Answers[AnswersBefore + I]))),
                                           UTF8_TO_TCHAR(stormscars::verdictName(stormscars::Verdict(Want[I]))));
        }
        // A Storm preset is cosmetic: the only hazard is the test flood.
        for (const stormscars::Event& E : Scars.CurrentLedger().events)
            if (E.origin != stormscars::Origin::Test || E.kind != stormscars::Hazard::Flood)
                return TEXT("the ledger holds a hazard nobody staged (cosmetic weather must not make one)");
        for (const stormscars::Cue& C : Rider->Cues)
            if (C.kind == stormscars::Hazard::Flood && C.sound == stormscars::Sound::RushingWater && C.hasSafe && C.loudness > 0 && !C.text.empty())
                return FString();
        return FString::Printf(TEXT("no flood cue with rushing water and a safe place at (%.0f, %.0f); %d cues"), Self.GetActorLocation().X,
                               Self.GetActorLocation().Y, int32(Rider->Cues.size()));
    }
    case 2:
    {
        // This client's own collision mid-span: the new deck, not a scar.
        const auto F = bridgespan::detail::frame(*Bridge->GetSite());
        if (!TraceHits(Self, Bridge, F.cx, F.cy, bridgespan::detail::cm(Bridge->GetSite()->deckTop) + 150, TEXT("BridgeSpan_Deck_")))
            return TEXT("no deck collision mid-span on this client after the repair");
        return FString();
    }
    case 3:
    case 5:
    {
        const stormscars::Mark Mark = Step == 3 ? stormscars::Mark::Blowdown : stormscars::Mark::Scree;
        const stormscars::Piece* P = StormScarsProbeSolid(Scars, Mark);
        const FString Prefix = FString::Printf(TEXT("StormScars_%s_"), UTF8_TO_TCHAR(stormscars::markName(Mark)));
        if (!P || !TraceHits(Self, &Scars, P->box.x, P->box.y, P->box.z + P->box.hz + 150, *Prefix))
            return FString::Printf(TEXT("this client's trace does not land on a %s"), *Prefix);
        return FString();
    }
    case 7:
        if (Scars.CountSolids(stormscars::Mark::Blowdown) != 0)
            return TEXT("rotted timber kept its collision");
        if (!BlowdownAt.IsZero() && TraceHits(Self, &Scars, BlowdownAt.X, BlowdownAt.Y, BlowdownAt.Z + 150, TEXT("StormScars_Blowdown_")))
            return TEXT("a trace still lands on the rotted timber");
        return FString();
    default:
        return FString();
    }
}

void UStormScarsProbe::DriveWater(AHorseRunner& Self, const AStormScars& Scars, float DeltaTime)
{
    const ABridgeSpanActor* Bridge = ABridgeSpanActor::Find(GetWorld());
    const UStreamFordFeature* Stream = GetWorld()->GetSubsystem<UStreamFordFeature>();
    UBridgeSpanAction* Action = Self.FindComponentByClass<UBridgeSpanAction>();
    UStormScarsRider* Rider = Self.FindComponentByClass<UStormScarsRider>();
    AHorseRunner* Peer = StormScarsProbePeer(GetWorld(), Self);
    const UStormScarsProbe* PeerProbe = Peer ? Peer->FindComponentByClass<UStormScarsProbe>() : nullptr;
    if (!Bridge || !Bridge->IsPlaced() || !Stream || !Stream->IsReady() || !Action || !Rider || !PeerProbe)
    {
        if (Elapsed > 40)
            Fail(TEXT("the bridge and stream never placed (needs StreamFord, BridgeSpan and -FieldPatches=3x2)"));
        return;
    }
    const bridgespan::State State = Bridge->GetState();
    const stormscars::Ledger& L = Scars.CurrentLedger();

    if (!bStarted)
    {
        const APlayerState* Mine = Self.GetPlayerState();
        const APlayerState* Theirs = Peer->GetPlayerState();
        if (!Mine || !Theirs || !Scars.MatchesAuthority())
            return;
        if (!L.events.empty() || State.phase != bridgespan::Phase::Unbuilt)
            return Fail(TEXT("the probe needs a fresh ledger and site: run with -StormScarsNoSave -BridgeSpanNoSave -StormScarsHourSeconds=0"));
        bFirst = Mine->GetPlayerId() < Theirs->GetPlayerId();
        RouteToApproach(*Bridge, *Stream, bFirst ? 0 : 1);
        bStarted = true;
        Self.RequestGait(EHorseGait::Gallop);
        return;
    }
    if (!bArrived)
    {
        if (!Ride(Self, DeltaTime))
            return;
        bArrived = true;
        SetStage(1);
        return;
    }
    if (Index < 0)
    {
        if (bFirst && !bSent && PeerProbe->Stage >= 1)
        {
            bSent = true;
            Action->ServerBuild();
        }
        if (State.phase != bridgespan::Phase::Intact || !Bridge->DigestMatches() || !Scars.MatchesAuthority())
            return;
        Index = 0;
        bSent = false;
        Waiting = 0;
        SetStage(10);
        return;
    }
    const auto& Steps = stormscars::plan::steps();
    if (Index >= int32(Steps.size()))
        return;
    const stormscars::plan::Step& Step = Steps[Index];
    const bool bActs = Step.rebuild ? !bFirst : bFirst;
    if (!bSent)
    {
        if (PeerProbe->Stage < 10 + Index)
            return;
        bSent = true;
        ExpectHour += Step.advance;
        ExpectEvents += int32(Step.propose.size());
        if (!bActs)
            return;
        AnswersBefore = Rider->Answers.Num();
        ExpectAnswers = 0;
        if (Step.rebuild)
            Action->ServerBuild();
        auto Send = [&](stormscars::Hazard Kind, FVector2D At, float Radius) {
            Rider->ServerTestEvent(uint8(Kind), uint8(stormscars::Variant::Plain), 1, At, Radius, 0);
            ++ExpectAnswers;
        };
        if (Index == 0)
        {
            // Cosmetic weather first: it must never reach the ledger.
            if (UWeatherRemote* Remote = Self.FindComponentByClass<UWeatherRemote>())
                Remote->ServerSetWeather(uint8(Weather::EPreset::Storm), 0);
            else
                return Fail(TEXT("no Weather remote on the horse: add Weather to the features"));
            Send(stormscars::Hazard::Flood, FVector2D(-1e6, -1e6), 1000);
        }
        for (stormscars::Hazard Kind : Step.propose)
            Send(Kind, FVector2D::ZeroVector, 0);
        if (Index == 0)
            Send(stormscars::Hazard::Flood, FVector2D::ZeroVector, 0);
        if (Step.advance)
        {
            Rider->ServerTestAdvance(int32(Step.advance));
            ++ExpectAnswers;
        }
        return;
    }

    Waiting += DeltaTime;
    bool bReady = L.hour == ExpectHour && int32(L.events.size()) == ExpectEvents && StormScarsProbePeaksApplied(L) && Scars.MatchesAuthority() &&
                  Bridge->DigestMatches();
    if (Step.rebuild)
        bReady &= State.phase == bridgespan::Phase::Rebuilt;
    if (bActs && !Step.rebuild)
        bReady &= Rider->Answers.Num() >= AnswersBefore + ExpectAnswers;
    FString Extra;
    if (bReady)
        Extra = ExtraChecks(Index, Self, Scars);
    // The cue refreshes twice a second: give it a moment before failing on it.
    if (bReady && Index == 0 && !Extra.IsEmpty() && Extra.StartsWith(TEXT("no flood cue")) && Waiting < 8)
        return;
    if (!bReady)
    {
        if (Waiting > 15)
            Fail(FString::Printf(TEXT("step %s never arrived: hour %u of %u, %d of %d hazards, digests %s, bridge %s"), UTF8_TO_TCHAR(Step.name), L.hour,
                                 ExpectHour, int32(L.events.size()), ExpectEvents, Scars.MatchesAuthority() ? TEXT("match") : TEXT("differ"),
                                 UTF8_TO_TCHAR(bridgespan::phaseName(State.phase))));
        return;
    }
    const std::string Why = stormscars::plan::judge(size_t(Index), *Scars.GetTerrain(), L, Scars.Scars(), !State.standing());
    if (!Why.empty())
        return Fail(FString::Printf(TEXT("%s: %s"), UTF8_TO_TCHAR(Step.name), *StormScarsProbeName(Why)));
    if (!Extra.IsEmpty())
        return Fail(FString::Printf(TEXT("%s: %s"), UTF8_TO_TCHAR(Step.name), *Extra));
    if (Index == 3)
        if (const stormscars::Piece* P = StormScarsProbeSolid(Scars, stormscars::Mark::Blowdown))
            BlowdownAt = FVector(P->box.x, P->box.y, P->box.z + P->box.hz);
    Notes.Add(FString::Printf(TEXT("%s at hour %u: %s"), UTF8_TO_TCHAR(Step.name), L.hour, *StormScarsProbeName(Scars.TravelNow().summary())));
    UE_LOG(LogTemp, Display, TEXT("StormScarsProbe %s"), *Notes.Last());
    if (FApp::CanEverRender() && FParse::Param(FCommandLine::Get(), TEXT("StormScarsViews")))
    {
        const FString Dir = FPaths::ProjectDir() / TEXT("ValidationCaptures/Local/StormScars");
        IFileManager::Get().MakeDirectory(*Dir, true);
        const FString Name = FString::Printf(TEXT("Rider%d-Step%d"), bFirst ? 1 : 2, Index);
        FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(Dir / Name), false, false);
    }
    SetStage(uint8(11 + Index));
    ++Index;
    bSent = false;
    Waiting = 0;
    if (Index == int32(Steps.size()))
        Pass(FString::Printf(TEXT("%s: %d steps judged from this client's scars and collision; cosmetic weather, an off-field hazard and a "
                                  "duplicate flood refused; %d hazards; digest matches the server"),
                             bFirst ? TEXT("staged") : TEXT("repaired"), Index, int32(L.events.size())));
}

int32 UStormScarsProbe::CoverInBurn(const ASuccession& Surface, double X, double Y)
{
    int32 N = 0;
    for (const succession::PatchLife& Patch : Surface.Lives())
        for (const succession::Cover& Plant : Patch.cover)
            N += FVector2D::Distance(FVector2D(Plant.x, Plant.y), FVector2D(X, Y)) < 600;
    return N;
}

void UStormScarsProbe::DriveGrowth(AHorseRunner& Self, const AStormScars& Scars, float DeltaTime)
{
    const ASuccession* Surface = ASuccession::Find(GetWorld());
    UStormScarsRider* Rider = Self.FindComponentByClass<UStormScarsRider>();
    AHorseRunner* Peer = StormScarsProbePeer(GetWorld(), Self);
    const UStormScarsProbe* PeerProbe = Peer ? Peer->FindComponentByClass<UStormScarsProbe>() : nullptr;
    if (!Surface || !Surface->IsBuilt() || !Rider || !PeerProbe || !Scars.GetTerrain())
    {
        if (Elapsed > 40)
            Fail(TEXT("the living surface never grew (needs Succession and -FieldPatches=6x1)"));
        return;
    }
    const stormscars::Ledger& L = Scars.CurrentLedger();
    const genfield::Layout& Layout = Scars.GetTerrain()->field->layout;
    const double Ox = double(Layout.originX), Oy = double(Layout.originY);
    if (!bStarted)
    {
        const APlayerState* Mine = Self.GetPlayerState();
        const APlayerState* Theirs = Peer->GetPlayerState();
        if (!Mine || !Theirs || !Scars.MatchesAuthority() || !Surface->MatchesAuthority())
            return;
        if (!L.events.empty())
            return Fail(TEXT("the probe needs a fresh ledger: run with -StormScarsNoSave -SuccessionNoSave -StormScarsHourSeconds=0"));
        bFirst = Mine->GetPlayerId() < Theirs->GetPlayerId();
        bStarted = true;
        StartSeason = Surface->CurrentLedger().season;
        // The gale takes the forest (patch 1); the fire is centred on the living tree farthest from
        // it, wherever the field grows trees.
        double Far = -1;
        for (const succession::PatchLife& Patch : Surface->Lives())
            for (const succession::Tree& Tree : Patch.trees)
            {
                const double D = FVector2D::Distance(FVector2D(Tree.x, Tree.y), FVector2D(Ox + 1500, Oy + 500));
                if (succession::living(Tree.stage) && D > Far)
                    Far = D, FireX = Tree.x, FireY = Tree.y;
            }
        if (Far < 1900)
            return Fail(TEXT("no living tree well away from the gale to burn"));
        CoverBefore = CoverInBurn(*Surface, FireX, FireY);
        if (CoverBefore < 20)
            return Fail(FString::Printf(TEXT("only %d cover plants around the tree the fire will burn"), CoverBefore));
        Index = 0;
        SetStage(10);
        return;
    }
    // The fire at that tree, the gale in the forest (patch 1); then two seasons, then 24.
    const uint32 Advance[] = {4, 2, 24};
    if (Index >= 3)
        return;
    if (!bSent)
    {
        if (PeerProbe->Stage < 10 + Index)
            return;
        bSent = true;
        ExpectHour += Advance[Index];
        ExpectEvents += Index == 0 ? 2 : 0;
        if (!bFirst)
            return;
        if (Index == 0)
        {
            Rider->ServerTestEvent(uint8(stormscars::Hazard::Fire), 0, 1, FVector2D(FireX, FireY), 700, 0);
            Rider->ServerTestEvent(uint8(stormscars::Hazard::Gale), 0, 1, FVector2D(Ox + 1500, Oy + 500), 1200, 90);
        }
        Rider->ServerTestAdvance(int32(Advance[Index]));
        return;
    }
    Waiting += DeltaTime;
    const succession::Ledger& Life = Surface->CurrentLedger();
    const bool bReady = L.hour == ExpectHour && int32(L.events.size()) == ExpectEvents && StormScarsProbePeaksApplied(L) && Scars.MatchesAuthority() &&
                        Surface->MatchesAuthority() && Life.season == StartSeason + L.hour;
    if (!bReady)
    {
        if (Waiting > 20)
            Fail(FString::Printf(TEXT("growth step %d never arrived: hour %u of %u, season %u (started %u), surface digest %s; run the server with "
                                      "-StormScarsSeasonHours=1"),
                                 Index, L.hour, ExpectHour, Life.season, StartSeason, Surface->MatchesAuthority() ? TEXT("matches") : TEXT("differs")));
        return;
    }
    int32 Burns = 0, Throws = 0;
    for (const succession::Disturbance& D : Life.disturbances)
    {
        Burns += D.kind == succession::Disturb::Burn && std::abs(D.x - FireX) < 1 && std::abs(D.radius - 700) < 1;
        Throws += D.kind == succession::Disturb::Windthrow && std::abs(D.x - (Ox + 1500)) < 1;
    }
    if (Burns != 1 || Throws != 1)
        return Fail(FString::Printf(TEXT("the living surface recorded %d burns and %d windthrows; expected one of each, once"), Burns, Throws));
    int32 Charred = 0, Thrown = 0;
    for (const succession::PatchLife& Patch : Surface->Lives())
        for (const succession::Tree& Tree : Patch.trees)
        {
            Charred += Tree.cause == succession::Cause::Burn || Tree.stage == succession::Stage::Resprout;
            Thrown += Tree.cause == succession::Cause::Windthrow;
        }
    const int32 Cover = CoverInBurn(*Surface, FireX, FireY);
    if (Index == 0 && Cover >= CoverBefore)
        return Fail(FString::Printf(TEXT("the fire burned no ground cover on this client (%d plants before, %d after)"), CoverBefore, Cover));
    if (Index == 1 && (Charred == 0 || Thrown == 0))
        return Fail(FString::Printf(TEXT("two seasons after the fire and gale: %d charred and %d thrown trees on this client"), Charred, Thrown));
    if (Index == 2 && Cover * 10 < CoverBefore * 9)
        return Fail(FString::Printf(TEXT("24 seasons on, the burn's cover has not returned on this client (%d of %d plants)"), Cover, CoverBefore));
    Notes.Add(FString::Printf(TEXT("hour %u: %d charred, %d thrown, %d of %d cover plants in the burn"), L.hour, Charred, Thrown, Cover, CoverBefore));
    UE_LOG(LogTemp, Display, TEXT("StormScarsProbe growth %s"), *Notes.Last());
    SetStage(uint8(11 + Index));
    ++Index;
    bSent = false;
    Waiting = 0;
    if (Index == 3)
        Pass(FString::Printf(TEXT("growth: fire and gale recorded once each by the living surface, the burn lost cover and grew it back; %s"), *FString::Join(Notes, TEXT("; "))));
}

void UStormScarsProbe::DriveLate(AHorseRunner& Self, const AStormScars& Scars, float DeltaTime)
{
    const ABridgeSpanActor* Bridge = ABridgeSpanActor::Find(GetWorld());
    UStormScarsRider* Rider = Self.FindComponentByClass<UStormScarsRider>();
    if (!Rider || !Scars.MatchesAuthority() || (Bridge && (!Bridge->IsPlaced() || !Bridge->DigestMatches())))
    {
        if (Elapsed > 40)
            Fail(TEXT("this late joiner's scars never matched the server's"));
        return;
    }
    // Long enough for any replayed flash or sound to have been played and counted.
    Settled += DeltaTime;
    if (Settled < 3)
        return;
    const stormscars::Ledger& L = Scars.CurrentLedger();
    if (L.events.empty())
        return Fail(TEXT("the late joiner sees no hazards in the ledger"));
    if (Scars.JoinedAtSeq() != L.events.back().seq || Scars.OneShots() != 0)
        return Fail(FString::Printf(TEXT("the late joiner joined at hazard %u of %u and replayed %d one-shot effects"), Scars.JoinedAtSeq(),
                                    L.events.back().seq, Scars.OneShots()));
    // -StormScarsProbeRebuild: this rider rides to bank A and repairs the lost span (F), as a player would.
    if (Bridge && FParse::Param(FCommandLine::Get(), TEXT("StormScarsProbeRebuild")) && !Bridge->GetState().standing())
    {
        const UStreamFordFeature* Stream = GetWorld()->GetSubsystem<UStreamFordFeature>();
        UBridgeSpanAction* Action = Self.FindComponentByClass<UBridgeSpanAction>();
        if (!Stream || !Stream->IsReady() || !Action)
            return;
        if (!bStarted)
        {
            RouteToApproach(*Bridge, *Stream, 0);
            Self.RequestGait(EHorseGait::Gallop);
            bStarted = true;
        }
        if (!Ride(Self, DeltaTime) || bArrived)
            return;
        bArrived = true;
        Action->ServerBuild();
        return;
    }
    // A rebuilt span may still be on its way from another rider.
    FString Expect = TEXT("Rebuilt");
    FParse::Value(FCommandLine::Get(), TEXT("StormScarsExpect="), Expect);
    if (Bridge && Expect.Equals(TEXT("Rebuilt"), ESearchCase::IgnoreCase) && !Bridge->GetState().standing() && Elapsed < 50)
        return;
    // Riders never make hazards on a server without -StormScarsTestEvents.
    if (FParse::Param(FCommandLine::Get(), TEXT("StormScarsExpectRefusal")))
    {
        if (!bSent)
        {
            bSent = true;
            ExpectEvents = int32(L.events.size());
            AnswersBefore = Rider->Answers.Num();
            Rider->ServerTestEvent(uint8(stormscars::Hazard::Fire), 0, 1, FVector2D::ZeroVector, 0, 0);
            return;
        }
        if (Rider->Answers.Num() <= AnswersBefore)
            return;
        if (Rider->Answers.Last() != uint8(stormscars::Verdict::Malformed) || int32(L.events.size()) != ExpectEvents)
            return Fail(TEXT("a rider's hazard was accepted on a server without -StormScarsTestEvents"));
    }
    const int32 Kit = Scars.CountPieces(stormscars::Mark::BrokenDeckEnd) + Scars.CountPieces(stormscars::Mark::SnappedPost);
    if (Bridge)
    {
        const bridgespan::State State = Bridge->GetState();
        const bridgespan::Site& S = *Bridge->GetSite();
        const auto F = bridgespan::detail::frame(S);
        const bool bDeck = TraceHits(Self, Bridge, F.cx, F.cy, bridgespan::detail::cm(S.deckTop) + 150, TEXT("BridgeSpan_Deck_"));
        const bool bScarMidSpan = TraceHits(Self, &Scars, F.cx, F.cy, bridgespan::detail::cm(S.deckTop) + 150, TEXT("StormScars_"));
        if (Expect.Equals(TEXT("Lost"), ESearchCase::IgnoreCase) && (State.standing() || Kit != 8 || bDeck || bScarMidSpan))
            return Fail(FString::Printf(TEXT("late joiner expected the lost span: phase %s, %d kit pieces, deck collision %d, scar collision %d"),
                                        UTF8_TO_TCHAR(bridgespan::phaseName(State.phase)), Kit, int32(bDeck), int32(bScarMidSpan)));
        if (Expect.Equals(TEXT("Rebuilt"), ESearchCase::IgnoreCase) && (!State.standing() || Kit != 0 || !bDeck))
            return Fail(FString::Printf(TEXT("late joiner expected the rebuilt span: phase %s, %d kit pieces, deck collision %d"),
                                        UTF8_TO_TCHAR(bridgespan::phaseName(State.phase)), Kit, int32(bDeck)));
    }
    Pass(FString::Printf(TEXT("late joiner at hour %u: %d hazards, no one-shot replayed, bridge %s with %d kit pieces%s; %s; digest matches the server"),
                         L.hour, int32(L.events.size()), *Expect, Kit,
                         bArrived ? *FString::Printf(TEXT(", repaired by this rider after %d jumps"), Jumps) : TEXT(""),
                         *StormScarsProbeName(Scars.TravelNow().summary())));
}
