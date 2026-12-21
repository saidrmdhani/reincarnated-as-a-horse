#include "Features/BridgeSpan/BridgeSpanProbe.h"

#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/BridgeSpan/BridgeSpanActor.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/StreamFord/StreamFordActor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerState.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

namespace
{
AHorseRunner* BridgeSpanProbePeer(UWorld* World, const AHorseRunner& Self)
{
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (*It != &Self)
            return *It;
    return nullptr;
}

constexpr double BridgeSpanProbeReach = 55; // A waypoint counts as reached within this distance.

FVector2D BridgeSpanProbePoint(const stream::detail::P2& P) { return FVector2D(P.x, P.y); }

int32 BridgeSpanProbeCount(const TArray<uint8>& Results, bridgespan::Verdict Verdict)
{
    int32 N = 0;
    for (uint8 R : Results)
        N += R == uint8(Verdict);
    return N;
}
} // namespace

void UBridgeSpanProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UBridgeSpanProbe, Stage);
}

void UBridgeSpanProbe::ServerStage_Implementation(uint8 InStage)
{
    Stage = InStage;
}

void UBridgeSpanProbe::SetStage(uint8 InStage)
{
    Stage = InStage;
    ServerStage(InStage);
}

bool UBridgeSpanProbe::Ride(AHorseRunner& Self)
{
    const FVector At = Self.GetActorLocation();
    const FVector2D Here(At.X, At.Y);
    while (Next < Route.Num() && FVector2D::Distance(Here, Route[Next]) < BridgeSpanProbeReach)
        ++Next;
    if (Next >= Route.Num())
        return true;
    Self.AddMovementInput(FVector((Route[Next] - Here).GetSafeNormal(), 0));
    return false;
}

bool UBridgeSpanProbe::TraceHits(const AHorseRunner& Self, const ABridgeSpanActor& Bridge, const FVector& From, double Depth, const TCHAR* Prefix) const
{
    FHitResult Hit;
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(BridgeSpanProbe), false, &Self);
    if (!GetWorld()->LineTraceSingleByChannel(Hit, From, From - FVector(0, 0, Depth), ECC_Visibility, Query))
        return false;
    return Hit.GetActor() == &Bridge && Hit.GetComponent() && Hit.GetComponent()->GetName().StartsWith(Prefix);
}

bool UBridgeSpanProbe::CheckDeck(AHorseRunner& Self, const ABridgeSpanActor& Bridge, float DeltaTime)
{
    const bridgespan::Site& S = *Bridge.GetSite();
    const auto F = bridgespan::detail::frame(S);
    const FVector At = Self.GetActorLocation();
    const double Along = F.along(At.X, At.Y), Down = F.down(At.X, At.Y);
    if (std::abs(Along) > bridgespan::detail::cm(S.halfSpan) - 20 || std::abs(Down) > bridgespan::detail::cm(S.halfWidth) - 20)
    {
        Falling = 0;
        return true;
    }
    Falling = Self.GetCharacterMovement()->IsFalling() ? Falling + DeltaTime : 0;
    if (Falling > 0.25f)
    {
        Fail(FString::Printf(TEXT("fell over the deck at (%.0f, %.0f)"), At.X, At.Y));
        return false;
    }
    const double Gap = At.Z - Self.GetCapsuleComponent()->GetScaledCapsuleHalfHeight() - bridgespan::detail::cm(S.deckTop);
    LowestGap = FMath::Min(LowestGap, Gap);
    HighestGap = FMath::Max(HighestGap, Gap);
    if (Gap < -5 || Gap > 15)
    {
        Fail(FString::Printf(TEXT("stood %.1f cm from the deck top over the span at (%.0f, %.0f)"), Gap, At.X, At.Y));
        return false;
    }
    // This client's own collision: a trace straight down must hit one of the bridge's deck boxes.
    if (!TraceHits(Self, Bridge, At, 300, TEXT("BridgeSpan_Deck_")))
    {
        Fail(FString::Printf(TEXT("no deck collision under the horse at (%.0f, %.0f) on this client"), At.X, At.Y));
        return false;
    }
    ++DeckSamples;
    return true;
}

void UBridgeSpanProbe::DriveLate(AHorseRunner& Self, const ABridgeSpanActor& Bridge)
{
    FString Expect = TEXT("Rebuilt");
    FParse::Value(FCommandLine::Get(), TEXT("BridgeSpanExpect="), Expect);
    const bridgespan::State State = Bridge.GetState();
    const bridgespan::Site& S = *Bridge.GetSite();
    const FString Phase = UTF8_TO_TCHAR(bridgespan::phaseName(State.phase));
    if (!Phase.Equals(Expect, ESearchCase::IgnoreCase))
        return Fail(FString::Printf(TEXT("late joiner sees phase %s, expected %s"), *Phase, *Expect));
    const auto F = bridgespan::detail::frame(S);
    const FVector Middle(F.cx, F.cy, bridgespan::detail::cm(S.deckTop) + 150);
    const int32 Bays = Bridge.CountSolids(bridgespan::Kind::Deck), Abutments = Bridge.CountSolids(bridgespan::Kind::Abutment);
    const int32 Debris = Bridge.CountLooks(bridgespan::Kind::Debris);
    if (Abutments != 2)
        return Fail(FString::Printf(TEXT("late joiner has %d abutments, expected 2"), Abutments));
    if (State.standing())
    {
        if (Bays != int32(S.bays) || Bridge.CountSolids(bridgespan::Kind::Rail) != 2 * int32(S.bays) || Debris != 0)
            return Fail(FString::Printf(TEXT("late joiner has %d deck bays (expected one deck of %lld) and %d debris"), Bays,
                                        static_cast<long long>(S.bays), Debris));
        if (!TraceHits(Self, Bridge, Middle, 300, TEXT("BridgeSpan_Deck_")))
            return Fail(TEXT("late joiner has no deck collision mid-span"));
    }
    else
    {
        if (Bays != 0 || Bridge.CountSolids(bridgespan::Kind::Rail) != 0 || Debris == 0)
            return Fail(FString::Printf(TEXT("late joiner sees a missing span with %d deck bays and %d debris"), Bays, Debris));
        if (TraceHits(Self, Bridge, Middle, 160, TEXT("BridgeSpan_")))
            return Fail(TEXT("late joiner still has collision over the lost span"));
    }
    Pass(FString::Printf(TEXT("late joiner: phase %s, generation %u, %d events, %d deck bays, %d debris; digest matches the server"), *Phase,
                         State.generation, Bridge.HistoryLength(), Bays, Debris));
}

void UBridgeSpanProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    const ABridgeSpanActor* Bridge = ABridgeSpanActor::Find(GetWorld());
    const UStreamFordFeature* Stream = GetWorld()->GetSubsystem<UStreamFordFeature>();
    UBridgeSpanAction* Action = Self.FindComponentByClass<UBridgeSpanAction>();
    AHorseRunner* Peer = BridgeSpanProbePeer(GetWorld(), Self);
    const UBridgeSpanProbe* PeerProbe = Peer ? Peer->FindComponentByClass<UBridgeSpanProbe>() : nullptr;
    // Tools/test-server.sh gives up 90 s after launch, boot and field generation included.
    if (Elapsed > 65)
        return Fail(FString::Printf(TEXT("timed out at step %d, waypoint %d of %d"), int32(Step), Next, Route.Num()));
    if (!Bridge || !Bridge->IsPlaced() || !Stream || !Stream->IsReady() || !Action || !Peer || !PeerProbe)
    {
        if (Elapsed > 30)
            Fail(TEXT("the bridge never placed on this client (needs GenerationField, StreamFord, BridgeSpan and -FieldPatches=3x2)"));
        return;
    }
    // Wait for each new history to reach this client and match the server's digest.
    if (!Bridge->DigestMatches())
    {
        Unmatched += DeltaTime;
        if (Unmatched > 10)
            Fail(FString::Printf(TEXT("this client's bridge digest %016llx never matched the server's %016llx"),
                                 static_cast<unsigned long long>(Bridge->LocalDigest()), static_cast<unsigned long long>(Bridge->AuthorityDigest())));
        return;
    }
    Unmatched = 0;
    if (FParse::Param(FCommandLine::Get(), TEXT("BridgeSpanProbeLate")))
        return DriveLate(Self, *Bridge);

    const bridgespan::Site& S = *Bridge->GetSite();
    const bridgespan::Design& D = Bridge->GetDesign();
    const stream::Ground& G = *Stream->GetStream();
    const bridgespan::State State = Bridge->GetState();
    // Over the deck to `Bank`'s approach end.
    auto CrossTo = [&](int32 Bank) {
        Route = {BridgeSpanProbePoint(bridgespan::approachEnd(S, D, 1 - Bank, Lane)), BridgeSpanProbePoint(bridgespan::approachEnd(S, D, Bank, Lane))};
        Next = 0;
        DeckSamples = 0;
        Self.RequestGait(EHorseGait::Trot);
    };
    switch (Step)
    {
    case EStep::Wait:
    {
        const APlayerState* Mine = Self.GetPlayerState();
        const APlayerState* Theirs = Peer->GetPlayerState();
        if (!Mine || !Theirs)
            return;
        if (State.phase != bridgespan::Phase::Unbuilt)
            return Fail(TEXT("the site must start unbuilt: run the server with -BridgeSpanNoSave"));
        bFirst = Mine->GetPlayerId() < Theirs->GetPlayerId();
        Home = bFirst ? 0 : 1;
        Lane = bFirst ? -70 : 70;
        // Upstream of the spring on this rider's bank, then along the bank to the approach.
        const FVector2D End = BridgeSpanProbePoint(bridgespan::approachEnd(S, D, Home, Lane));
        const auto& Spring = G.centreLine().front();
        const double Across = (End.X - G.fordX()) * G.acrossX() + (End.Y - G.fordY()) * G.acrossY();
        Route = {FVector2D(Spring.x - G.downX() * 400 + G.acrossX() * Across, Spring.y - G.downY() * 400 + G.acrossY() * Across), End};
        Next = 0;
        // Neither rider builds until both have seen the site unbuilt.
        SetStage(1);
        Step = EStep::Ready;
        return;
    }
    case EStep::Ready:
        if (PeerProbe->Stage < 1)
            return;
        Self.RequestGait(EHorseGait::Gallop);
        Step = EStep::ToHome;
        return;
    case EStep::ToHome:
        if (!Ride(Self))
            return;
        // Two requests at once from each rider: four in all, and exactly one may be accepted.
        RepliesBefore = Action->Results.Num();
        Action->ServerBuild();
        Action->ServerBuild();
        Step = EStep::BuildReplies;
        return;
    case EStep::BuildReplies:
    {
        if (Action->Results.Num() < RepliesBefore + 2 || !State.standing())
            return;
        const int32 Accepted = BridgeSpanProbeCount(Action->Results, bridgespan::Verdict::Accepted);
        const int32 Duplicates = BridgeSpanProbeCount(Action->Results, bridgespan::Verdict::Duplicate);
        if (Accepted > 1 || Accepted + Duplicates != 2 || Action->Results.Last() != uint8(bridgespan::Verdict::Duplicate))
            return Fail(FString::Printf(TEXT("two build requests gave %d accepted and %d duplicates; the second must be a duplicate"), Accepted, Duplicates));
        if (State.phase != bridgespan::Phase::Intact || State.generation != 1 || Bridge->HistoryLength() != 1)
            return Fail(FString::Printf(TEXT("after the builds: phase %s, generation %u, %d events; expected one build"),
                                        UTF8_TO_TCHAR(bridgespan::phaseName(State.phase)), State.generation, Bridge->HistoryLength()));
        if (Bridge->CountSolids(bridgespan::Kind::Deck) != int32(S.bays) || Bridge->CountLooks(bridgespan::Kind::Post) != 2 * int32(S.bays + 1))
            return Fail(FString::Printf(TEXT("%d deck bays and %d posts; expected one deck of %lld bays"), Bridge->CountSolids(bridgespan::Kind::Deck),
                                        Bridge->CountLooks(bridgespan::Kind::Post), static_cast<long long>(S.bays)));
        SetStage(2);
        Step = EStep::WaitPeer;
        return;
    }
    case EStep::WaitPeer:
        if (PeerProbe->Stage < 2)
            return;
        // Over and back: both riders pass on the span, and each rides both approaches.
        CrossTo(1 - Home);
        Route.Add(BridgeSpanProbePoint(bridgespan::approachEnd(S, D, Home, Lane)));
        Step = EStep::Cross;
        return;
    case EStep::Cross:
        if (!CheckDeck(Self, *Bridge, DeltaTime) || !Ride(Self))
            return;
        if (DeckSamples < 20)
            return Fail(FString::Printf(TEXT("only %d footing samples over the deck in two crossings"), DeckSamples));
        SetStage(3);
        Step = EStep::Destroy;
        return;
    case EStep::Destroy:
    {
        if (bFirst && !bDamageSent && PeerProbe->Stage >= 3)
        {
            bDamageSent = true;
            RepliesBefore = Action->Results.Num();
            Action->ServerTestDamage();
        }
        // The state and the reply travel separately; wait for both.
        if (State.phase != bridgespan::Phase::Missing || (bFirst && (!bDamageSent || Action->Results.Num() <= RepliesBefore)))
            return;
        if (bFirst && Action->Results.Last() != uint8(bridgespan::Verdict::Accepted))
            return Fail(TEXT("the test event did not destroy the span"));
        const auto F = bridgespan::detail::frame(S);
        const double Top = bridgespan::detail::cm(S.deckTop);
        if (Bridge->CountSolids(bridgespan::Kind::Deck) != 0 || Bridge->CountSolids(bridgespan::Kind::Rail) != 0)
            return Fail(TEXT("the lost span kept deck or rail collision"));
        if (TraceHits(Self, *Bridge, FVector(F.cx, F.cy, Top + 150), 160, TEXT("BridgeSpan_")))
            return Fail(TEXT("a trace still hits the bridge where the deck was"));
        const auto Ramp = F.at(bridgespan::detail::cm(S.halfSpan) + bridgespan::detail::cm(S.runB) / 2, 0);
        if (Bridge->CountSolids(bridgespan::Kind::Abutment) != 2 || !TraceHits(Self, *Bridge, FVector(Ramp.x, Ramp.y, Top + 150), 300, TEXT("BridgeSpan_Abutment_")))
            return Fail(TEXT("the abutments lost their collision with the span"));
        if (Bridge->CountLooks(bridgespan::Kind::Debris) == 0)
            return Fail(TEXT("no debris on the banks after the span was lost"));
        // Home by the return path: the ford, or the raised route when it is closed.
        Route.Reset();
        for (const auto& P : bridgespan::returnRoute(G, S, D, Home, Lane))
            Route.Add(BridgeSpanProbePoint(P));
        Next = 0;
        Self.RequestGait(EHorseGait::Canter);
        Falling = 0;
        Step = EStep::Return;
        return;
    }
    case EStep::Return:
    {
        const FVector At = Self.GetActorLocation();
        const stream::Water W = Stream->WaterAt(At);
        if (W.wet)
        {
            DeepestWade = FMath::Max(DeepestWade, W.depth);
            if (W.depth > G.design().wadeLimit + 2)
                return Fail(FString::Printf(TEXT("the return path waded %.1f cm deep, beyond the %.0f cm limit"), W.depth, G.design().wadeLimit));
        }
        Falling = Self.GetCharacterMovement()->IsFalling() ? Falling + DeltaTime : 0;
        if (Falling > 1)
            return Fail(FString::Printf(TEXT("fell on the return path at (%.0f, %.0f)"), At.X, At.Y));
        if (!Ride(Self))
            return;
        Home = 1 - Home; // Now on the other bank.
        SetStage(4);
        Step = EStep::Rebuild;
        RepliesBefore = Action->Results.Num();
        return;
    }
    case EStep::Rebuild:
    {
        // The second rider repairs; the first asks only once the repair is in, so its request is a duplicate.
        if (!bRebuildSent && ((!bFirst && PeerProbe->Stage >= 4) || (bFirst && State.phase == bridgespan::Phase::Rebuilt)))
        {
            bRebuildSent = true;
            Action->ServerBuild();
        }
        if (!bRebuildSent || Action->Results.Num() < RepliesBefore + 1 || State.phase != bridgespan::Phase::Rebuilt)
            return;
        const uint8 Expected = uint8(bFirst ? bridgespan::Verdict::Duplicate : bridgespan::Verdict::Accepted);
        if (Action->Results.Last() != Expected)
            return Fail(FString::Printf(TEXT("the %s repair was %s"), bFirst ? TEXT("second") : TEXT("first"),
                                        UTF8_TO_TCHAR(bridgespan::verdictName(bridgespan::Verdict(Action->Results.Last())))));
        if (State.generation != 2 || Bridge->HistoryLength() != 3 || Bridge->CountSolids(bridgespan::Kind::Deck) != int32(S.bays) ||
            Bridge->CountLooks(bridgespan::Kind::Debris) != 0)
            return Fail(FString::Printf(TEXT("after the repair: generation %u, %d events, %d deck bays, %d debris"), State.generation,
                                        Bridge->HistoryLength(), Bridge->CountSolids(bridgespan::Kind::Deck), Bridge->CountLooks(bridgespan::Kind::Debris)));
        CrossTo(1 - Home);
        Step = EStep::FinalCross;
        return;
    }
    case EStep::FinalCross:
        if (!CheckDeck(Self, *Bridge, DeltaTime) || !Ride(Self))
            return;
        if (DeckSamples < 10)
            return Fail(FString::Printf(TEXT("only %d footing samples over the rebuilt deck"), DeckSamples));
        Step = EStep::Done;
        return Pass(FString::Printf(TEXT("bank %s: one build of four requests, crossed both approaches, span destroyed and rebuilt (%s); "
                                         "footing %.1f to %.1f cm on the deck, deepest wade %.1f cm; digest matches the server"),
                                    bFirst ? TEXT("A") : TEXT("B"), bFirst ? TEXT("repair refused as a duplicate") : TEXT("repaired it"), LowestGap,
                                    HighestGap, DeepestWade));
    case EStep::Done:
        return;
    }
}

void UBridgeSpanProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    const ABridgeSpanActor* Bridge = ABridgeSpanActor::Find(GetWorld());
    if (!Bridge || !Bridge->IsPlaced() || !Bridge->GetState().standing() || Peer.GetCharacterMovement()->IsFalling())
        return;
    const bridgespan::Site& S = *Bridge->GetSite();
    const auto F = bridgespan::detail::frame(S);
    const FVector At = Peer.GetActorLocation();
    if (std::abs(F.along(At.X, At.Y)) > bridgespan::detail::cm(S.halfSpan) - 30 || std::abs(F.down(At.X, At.Y)) > bridgespan::detail::cm(S.halfWidth) - 30)
        return;
    // Remote horses are interpolated: a looser bound, and this copy only ever fails.
    const double Gap = At.Z - Peer.GetCapsuleComponent()->GetScaledCapsuleHalfHeight() - bridgespan::detail::cm(S.deckTop);
    if (Gap < -25)
        Fail(FString::Printf(TEXT("the other horse sank %.1f cm into the deck at (%.0f, %.0f)"), -Gap, At.X, At.Y));
}
