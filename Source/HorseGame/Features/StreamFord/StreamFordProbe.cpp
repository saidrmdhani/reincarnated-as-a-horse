#include "Features/StreamFord/StreamFordProbe.h"

#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/GlobeEntry/GlobeEntryActor.h"
#include "Features/GroundStreaming/GroundStreamingActor.h"
#include "Features/StreamFord/StreamFordActor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerState.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Pasture.h"
#include "UnrealClient.h"

namespace
{
AHorseRunner* StreamFordProbePeer(UWorld* World, const AHorseRunner& Self)
{
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (*It != &Self)
            return *It;
    return nullptr;
}

constexpr double StreamProbeApproach = 700; // From the ford along the main trail, each side.
constexpr double StreamProbeReach = 55;    // A waypoint counts as reached within this distance.

struct FStreamProbeSurface
{
    const genfield::Field* Field = nullptr;
    const stream::Ground* Water = nullptr;
    const streaming::Streamer* Tiles = nullptr;
};

FStreamProbeSurface StreamProbeSurface(UWorld& World, const AHorseRunner& Horse)
{
    if (const auto* Region = World.GetSubsystem<UGlobeEntryFeature>())
    {
        const auto* Rider = Horse.FindComponentByClass<UGlobeEntryRider>();
        const auto* Ground = AGroundStreaming::Find(&World);
        const auto* Tiles = Ground ? Ground->Streamer() : nullptr;
        if (Rider && Rider->HasArrived() && Tiles && Region->GetFord())
            return {&Tiles->field(), Region->GetFord(), Tiles};
        return {};
    }
    const auto* Field = AGenerationField::Find(&World);
    const auto* Feature = World.GetSubsystem<UStreamFordFeature>();
    if (Field && Field->IsBuilt() && Feature && Feature->IsReady() && Feature->DigestMatches())
        return {&Field->Definition(), Feature->GetStream(), nullptr};
    return {};
}
} // namespace

void UStreamFordProbe::Plan(const stream::Ground& G, bool bFirst, bool bRegional)
{
    // Keep separate lanes for the riders, including where the first rider
    // stops at the end of the return trip and the other comes round the spring.
    const double Lane = bFirst ? 70 : -70;
    // Regional riders always enter from -X; the stream's orientation depends on drainage.
    const bool bNearIsPositive = bRegional && G.acrossX() < 0;
    const FVector2D Across = FVector2D(G.acrossX(), G.acrossY()) * (bNearIsPositive ? -1 : 1);
    const FVector2D Ford = FVector2D(G.fordX(), G.fordY()) + FVector2D(G.downX(), G.downY()) * Lane;
    const double R = G.design().routeOffset();
    auto Add = [&](const FVector2D& P, bool bRaised) {
        Route.Add(P);
        RouteRaised.Add(bRaised);
    };
    auto Raised = [&](bool bForward) {
        const auto& Line = G.raisedRoute(); // From the +side fork round the spring to the -side fork.
        const int32 N = int32(Line.size());
        for (int32 K = 4; K < N - 1; K += 4)
        {
            const int32 I = bForward ? K : N - 1 - K;
            const auto& P = Line[I];
            const auto& A = Line[I - 1];
            const auto& B = Line[I + 1];
            const FVector2D Normal = FVector2D(B.y - A.y, A.x - B.x).GetSafeNormal();
            Add(FVector2D(P.x, P.y) + Normal * Lane, true);
        }
    };
    const FVector2D Near = Ford - Across * StreamProbeApproach, Far = Ford + Across * StreamProbeApproach;
    // Arena starts span both banks. Line up on the flat apron before entering the field
    // so a random start cannot send a rider diagonally into the steep southern runout.
    if (!bRegional)
        Add(FVector2D(G.fordX() - 1800, Near.Y - Lane * 1.5), false);
    Add(Near, false);
    if (G.design().fordClosed)
    {
        Add(Ford - Across * R, false);
        Raised(bNearIsPositive);
        Add(Far, true);
        Add(Ford + Across * R, false);
        Raised(!bNearIsPositive);
        Add(Near, true);
    }
    else
    {
        Add(Far, false);
        if (bFirst)
            Add(Near, false);
        else
        {
            Add(Ford + Across * R, false);
            Raised(!bNearIsPositive);
            Add(Near, true);
        }
    }
}

bool UStreamFordProbe::Track(const genfield::Field& Field, const streaming::Streamer* Tiles,
                            AHorseRunner& Horse, double SinkLimit, double FloatLimit)
{
    const FVector At = Horse.GetActorLocation();
    if (Horse.GetCharacterMovement()->IsFalling())
        return true;
    const double Bottom = At.Z - Horse.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    const genfield::Layout& L = Field.layout;
    const bool bOnField = At.X > L.originX && At.X < L.originX + L.patchesX * L.patchSize && At.Y > L.originY &&
                          At.Y < L.originY + L.patchesY * L.patchSize;
    if (!Tiles && !bOnField)
        return true;
    if (Tiles)
    {
        const auto* Tile = Tiles->tile(streaming::tileAt(Field, At.X, At.Y));
        if (!Tile || !Tile->hasCollision)
        {
            if (!Horse.IsLocallyControlled())
                return true; // The other rider can move before this peer installs the remote tile.
            Fail(FString::Printf(TEXT("%s is standing on a tile without streamed collision at %s"), *Horse.GetName(), *At.ToCompactString()));
            return false;
        }
    }
    const double Gap = Bottom - genfield::surfaceHeight(Field, At.X, At.Y);
    LowestGap = FMath::Min(LowestGap, Gap);
    HighestGap = FMath::Max(HighestGap, Gap);
    if (Gap < SinkLimit || Gap > FloatLimit)
    {
        Fail(FString::Printf(TEXT("%s stood %.1f cm from the built ground at (%.0f, %.0f), allowed %.0f to %.0f"), *Horse.GetName(), Gap, At.X,
                             At.Y, SinkLimit, FloatLimit));
        return false;
    }
    return true;
}

void UStreamFordProbe::RecordCrossing(const stream::Ground& G, const FVector& At, bool bWet)
{
    const double X = At.X - G.fordX(), Y = At.Y - G.fordY();
    const double Side = X * G.acrossX() + Y * G.acrossY();
    const double Along = X * G.downX() + Y * G.downY();
    if (PreviousSide != 0 && FMath::Sign(Side) != FMath::Sign(PreviousSide))
    {
        if (bWet)
            ++Wades;
        else if (Along < -G.design().fordDistance)
            ++DryCrossings;
    }
    PreviousSide = Side;
}

void UStreamFordProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    AHorseRunner* Peer = StreamFordProbePeer(GetWorld(), Self);
    const FStreamProbeSurface Surface = StreamProbeSurface(*GetWorld(), Self);
    if (!Surface.Field || !Surface.Water || !Peer)
    {
        if (Elapsed > 40)
            Fail(TEXT("the rider never reached a ford with matching terrain and water"));
        return;
    }
    const stream::Ground& G = *Surface.Water;
    const bool bRegional = Surface.Tiles != nullptr;
    if (Next == INDEX_NONE)
    {
        const APlayerState* Mine = Self.GetPlayerState();
        const APlayerState* Theirs = Peer->GetPlayerState();
        if (!Mine || !Theirs)
            return;
        Plan(G, Mine->GetPlayerId() < Theirs->GetPlayerId(), bRegional);
        if (FParse::Param(FCommandLine::Get(), TEXT("StreamChannelReview")))
        {
            if (!bRegional || G.design().fordClosed || !FApp::CanEverRender())
                return Fail(TEXT("Channel review needs an open regional ford and two rendered clients"));
            const bool bFirst = Mine->GetPlayerId() < Theirs->GetPlayerId();
            BankStart = Route.Num();
            const double BankX = bFirst ? -445 : -735;
            const double StartY = bFirst ? 390 : -390;
            for (const double Y : {StartY, -StartY, StartY})
            {
                Route.Add({BankX, Y});
                RouteRaised.Add(false);
            }
        }
        Next = 0;
        Self.RequestGait(EHorseGait::Trot);
    }
    if (!Track(*Surface.Field, Surface.Tiles, Self, -4, 16))
        return;
    const FVector At = Self.GetActorLocation();
    const stream::Water W = G.water(At.X, At.Y);
    AStreamWater* VisualWater = nullptr;
    if (BankStart != INDEX_NONE)
    {
        TActorIterator<AStreamWater> Water(GetWorld());
        if (Water)
            VisualWater = *Water;
        const double Across = (At.X - G.fordX()) * G.acrossX() + (At.Y - G.fordY()) * G.acrossY();
        if (VisualWater && !bCapturedImpact && VisualWater->ImpactCount(Self) && W.wet &&
            W.depth > 5 && FMath::Abs(Across) < 70)
        {
            bCapturedImpact = true;
            FScreenshotRequest::RequestScreenshot(TEXT("StreamFord_Impact"), true, true);
        }
        if (Next > BankStart && Next < Route.Num())
        {
            if (FMath::Abs(At.Y) < 115 && Self.GetCharacterMovement()->IsFalling())
            {
                AirAtSeam += DeltaTime;
                if (AirAtSeam > 0.08f)
                    return Fail(TEXT("lost footing at the channel tile seam"));
            }
            else
                AirAtSeam = 0;
            // Require stable observations on both sides, outside a small dead band.
            const int32 Side = At.Y > 24 ? 1 : At.Y < -24 ? -1 : 0;
            if (Side)
            {
                if (LastSeamSide && LastSeamSide != Side)
                {
                    ++SeamCrossings;
                    FScreenshotRequest::RequestScreenshot(
                        Side > 0 ? TEXT("StreamFord_AlongPositiveY") : TEXT("StreamFord_AlongNegativeY"), true, true);
                }
                LastSeamSide = Side;
            }
        }
    }
    if (Next < Route.Num() && RouteRaised[Next] && W.wet)
        return Fail(FString::Printf(TEXT("on the raised route but in %.1f cm of water at (%.0f, %.0f)"), W.depth, At.X, At.Y));
    if (W.wet)
    {
        if (G.design().fordClosed)
            return Fail(TEXT("the ford is closed, but the horse entered the water"));
        DeepestWade = FMath::Max(DeepestWade, W.depth);
        if (W.depth > G.design().wadeLimit + 2)
            return Fail(FString::Printf(TEXT("waded %.1f cm deep, beyond the %.0f cm limit"), W.depth, G.design().wadeLimit));
    }
    // A wade counts when the horse crosses the channel's centre line while in the water.
    if (Next < Route.Num())
        RecordCrossing(G, At, W.wet);
    if (Next < Route.Num())
    {
        const FVector2D To = Route[Next];
        const FVector2D Here(At.X, At.Y);
        if (FVector2D::Distance(Here, To) < StreamProbeReach)
            ++Next;
        else
            Self.AddMovementInput(FVector((To - Here).GetSafeNormal(), 0));
    }
    if (Next >= Route.Num())
    {
        const bool bClosed = G.design().fordClosed;
        const APlayerState* Mine = Self.GetPlayerState();
        const APlayerState* Theirs = Peer->GetPlayerState();
        const bool bFirst = Mine && Theirs && Mine->GetPlayerId() < Theirs->GetPlayerId();
        const int32 WadesWanted = bClosed ? 0 : bFirst ? 2 : 1;
        const int32 DryWanted = bClosed ? 2 : bFirst ? 0 : 1;
        if (Wades != WadesWanted)
            return Fail(FString::Printf(TEXT("finished the route with %d wades through the ford, expected %d"), Wades, WadesWanted));
        if (bRegional)
        {
            if (DryCrossings != DryWanted)
                return Fail(FString::Printf(TEXT("finished with %d dry high-trail crossings, expected %d"), DryCrossings, DryWanted));
            const UStreamFordProbe* Watcher = Peer->FindComponentByClass<UStreamFordProbe>();
            if (!Watcher || Watcher->Wades < (bClosed ? 0 : bFirst ? 1 : 2) || Watcher->DryCrossings < (bClosed ? 2 : bFirst ? 1 : 0))
            {
                if (Elapsed > 85)
                    Fail(TEXT("the peer's streamed crossings were not observed"));
                return;
            }
        }
        if (BankStart != INDEX_NONE)
        {
            if (!VisualWater || !VisualWater->HasContinuousWaterAt(0))
                return Fail(TEXT("rendered water height, depth tint or foam differs at the tile boundary"));
            if (SeamCrossings != 2 || !bCapturedImpact || !VisualWater->ImpactCount(*Peer))
                return Fail(FString::Printf(TEXT("missing rendered impacts or a bank traversal: %d seam crossings, %d own impacts, %d peer impacts"),
                    SeamCrossings, bCapturedImpact, VisualWater->ImpactCount(*Peer)));
            UE_LOG(LogTemp, Display, TEXT("StreamFord review: %d bank crossings; wet seam paint matches; %d own impacts, %d peer impacts"),
                SeamCrossings, VisualWater->ImpactCount(Self), VisualWater->ImpactCount(*Peer));
            SetComponentTickEnabled(false);
        }
        return Pass(FString::Printf(TEXT("%s: %d wades, %d dry high-trail crossings, deepest %.1f cm (limit %.0f); footing %.1f to %.1f cm; digest matches the server"),
                                   bClosed ? TEXT("raised route both ways, ford closed") : bFirst ? TEXT("ford out and back") : TEXT("ford out, raised route home"),
                                   Wades, DryCrossings, DeepestWade, G.design().wadeLimit, LowestGap, HighestGap));
    }
    if (Elapsed > (bRegional ? 85 : 60))
        Fail(FString::Printf(TEXT("waypoint %d of %d at %s after %.0f s"), Next, Route.Num(), *At.ToCompactString(), Elapsed));
}

void UStreamFordProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    const FStreamProbeSurface Surface = StreamProbeSurface(*GetWorld(), Peer);
    if (!Surface.Field || !Track(*Surface.Field, Surface.Tiles, Peer, -15, 40))
        return;
    const FVector At = Peer.GetActorLocation();
    RecordCrossing(*Surface.Water, At, Surface.Water->water(At.X, At.Y).wet);
}
