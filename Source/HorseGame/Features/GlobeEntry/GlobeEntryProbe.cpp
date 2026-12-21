#include "Features/GlobeEntry/GlobeEntryProbe.h"

#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/GlobeEntry/GlobeEntryActor.h"
#include "Features/GroundStreaming/GroundStreamingActor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Pasture.h"
#include "ProceduralMeshComponent.h"

namespace
{
AHorseRunner* GlobeEntryProbePeer(UWorld* World, const AHorseRunner& Self)
{
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (*It != &Self)
            return *It;
    return nullptr;
}

constexpr double GlobeEntryProbeOut = 4000;   // 40 m onto face b.
constexpr double GlobeEntryProbeBack = 1000;  // Return 10 m past the start.
constexpr double GlobeEntryProbeTimeout = 80; // test-server.sh gives up at 90 s.

// The face-edge points (y, z) of a tile's uploaded visual mesh, or none if it has no mesh.
TSet<FVector2f> GlobeEntryProbeSeam(const AGroundStreaming& Ground, int64 TileX, int64 TileY)
{
    TSet<FVector2f> Out;
    // GroundStreaming names each tile's components after its key (GroundStreamingPartName).
    const FName Name(*FString::Printf(TEXT("GroundVisual_%d_%d"), int32(TileX), int32(TileY)));
    auto* Visual = FindObjectFast<UProceduralMeshComponent>(const_cast<AGroundStreaming*>(&Ground), Name);
    const FProcMeshSection* Section = Visual ? Visual->GetProcMeshSection(0) : nullptr;
    if (Section)
        for (const FProcMeshVertex& V : Section->ProcVertexBuffer)
            if (V.Position.X == 0.0)
                Out.Add(FVector2f(float(V.Position.Y), float(V.Position.Z)));
    return Out;
}
} // namespace

void UGlobeEntryProbe::Remember(const streaming::Streamer& Stream)
{
    for (const auto& [Key, Tile] : Stream.tiles())
    {
        if (!Tile.hasCollision)
            continue;
        const FIntPoint Point(int32(Key.x), int32(Key.y));
        if (const uint64* First = FirstSolids.Find(Point))
        {
            if (Unloaded.Remove(Point) > 0)
            {
                ++Revisited;
                RevisitedDiffer += *First != Tile.checksum;
            }
        }
        else
        {
            FirstSolids.Add(Point, Tile.checksum);
        }
    }
    for (const auto& [Point, Sum] : FirstSolids)
    {
        const streaming::TileState* Tile = Stream.tile({Point.X, Point.Y});
        if (!Tile || !Tile->hasCollision)
            Unloaded.Add(Point);
    }
}

bool UGlobeEntryProbe::Track(const AGroundStreaming& Ground, AHorseRunner& Horse, double SinkLimit, double FloatLimit, float DeltaTime,
                             bool bLocal)
{
    const streaming::Streamer* Stream = Ground.Streamer();
    const FVector At = Horse.GetActorLocation();
    if (Horse.GetCharacterMovement()->IsFalling())
    {
        Falling += DeltaTime;
        if (Falling > 1.0f)
        {
            Fail(FString::Printf(TEXT("%s fell for over a second at %s"), *Horse.GetName(), *At.ToString()));
            return false;
        }
        return true;
    }
    Falling = 0;
    if (bLocal)
    {
        if (!Stream->canStand(At.X, At.Y))
        {
            Fail(FString::Printf(TEXT("%s is grounded where this client has no streamed collision at %s"), *Horse.GetName(), *At.ToString()));
            return false;
        }
        // Only a streamed tile counts: a blocker box (also the streaming actor's) or the arena below
        // would mean the horse is not on planet ground.
        const FFindFloorResult& Floor = Horse.GetCharacterMovement()->CurrentFloor;
        const UPrimitiveComponent* Under = Floor.HitResult.GetComponent();
        if (Floor.bBlockingHit && (!Ground.Owns(Under) || !Cast<UProceduralMeshComponent>(Under)))
        {
            Fail(FString::Printf(TEXT("%s stands on %s instead of a streamed tile at %s"), *Horse.GetName(),
                                 Under ? *Under->GetName() : TEXT("nothing"), *At.ToString()));
            return false;
        }
    }
    const streaming::TileState* Tile = Stream->tile(streaming::tileAt(Stream->field(), At.X, At.Y));
    if (!Tile || !Tile->hasCollision)
        return true; // A simulated proxy may run ahead of this client's streaming.
    const double Gap = At.Z - Horse.GetCapsuleComponent()->GetScaledCapsuleHalfHeight() - Ground.SurfaceZ(At);
    LowestGap = FMath::Min(LowestGap, Gap);
    HighestGap = FMath::Max(HighestGap, Gap);
    if (Gap < SinkLimit || Gap > FloatLimit)
    {
        Fail(FString::Printf(TEXT("%s stood %.1f cm from the streamed surface at %s"), *Horse.GetName(), Gap, *At.ToString()));
        return false;
    }
    return true;
}

void UGlobeEntryProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    const UGlobeEntryFeature* Feature = GetWorld()->GetSubsystem<UGlobeEntryFeature>();
    const AGroundStreaming* Ground = AGroundStreaming::Find(GetWorld());
    const UGlobeEntryRider* Rider = Self.FindComponentByClass<UGlobeEntryRider>();
    AHorseRunner* Peer = GlobeEntryProbePeer(GetWorld(), Self);
    if (Elapsed > GlobeEntryProbeTimeout)
        return Fail(FString::Printf(TEXT("still on leg %d at %s after %.0f s (placed %d, ready %d, refused %d)"), Leg,
                                    *Self.GetActorLocation().ToString(), Elapsed, Rider && Rider->bPlaced, Feature && Feature->IsReady(),
                                    Feature && Feature->IsRefused()));
    if (Feature && Feature->IsRefused())
        return Fail(TEXT("this client refused the globe region (desync or no region)"));
    if (!Feature || !Feature->IsReady() || !Ground || !Ground->Streamer() || !Rider || !Rider->bPlaced || !Peer)
        return;
    const globeentry::Region& Region = Feature->GetRegion();
    const streaming::Streamer& Stream = *Ground->Streamer();
    const globeentry::Start* Reserved = GlobeEntryArt::StartFor(Region, Rider->Slot);
    if (!Reserved)
        return;
    const globeentry::Start& Start = *Reserved;
    const FVector At = Self.GetActorLocation();
    if (Leg == 0)
    {
        // Wait until the server's move has reached this client and the horse rests on the ground.
        const bool bHere = FVector2D::Distance(FVector2D(At), FVector2D(Start.x, Start.y)) < 300;
        if (bHere && !Track(*Ground, Self, -3, 15, DeltaTime, true))
            return; // Landed on missing ground, or not on a streamed tile.
        Settled = bHere && !Self.GetCharacterMovement()->IsFalling() ? Settled + DeltaTime : 0;
        if (Settled < 0.5f)
            return;
        Leg = 1;
        Self.RequestGait(EHorseGait::Gallop);
        UE_LOG(LogTemp, Display, TEXT("GlobeEntryProbe: start %d at %s after %.1f s, galloping onto face %d"), Rider->Slot, *At.ToString(),
               Elapsed, Region.faces.b);
    }
    if (!Track(*Ground, Self, -3, 15, DeltaTime, true))
        return;
    Remember(Stream);
    const int32 Face = Region.ground->faceAt(At.X, At.Y);
    bSawA |= Leg == 1 && Face == Region.faces.a;
    bSawB |= bSawA && Face == Region.faces.b;
    bBackOnA |= bSawB && Leg == 2 && Face == Region.faces.a;
    // Mixed detail at the face edge while riding up to it: neighbouring tiles on either side at
    // different levels, whose uploaded meshes must share every point on x = 0 (no crack).
    if (Leg == 1 && At.X > -2500 && At.X < 0)
        for (const auto& [Key, Tile] : Stream.tiles())
        {
            const streaming::TileState* Other = Key.x == -1 && Tile.level >= 0 ? Stream.tile({0, Key.y}) : nullptr;
            if (!Other || Other->level < 0 || Other->level == Tile.level)
                continue;
            const TSet<FVector2f> Before = GlobeEntryProbeSeam(*Ground, -1, Key.y), After = GlobeEntryProbeSeam(*Ground, 0, Key.y);
            if (Before.Num() == 0 || After.Num() == 0)
                continue; // Applied in the streamer but not yet uploaded this frame.
            if (!Before.Difference(After).IsEmpty() || !After.Difference(Before).IsEmpty())
                return Fail(FString::Printf(TEXT("tiles -1,%lld (detail %d) and 0,%lld (detail %d) do not meet at the face edge: %d and %d edge points"),
                                            static_cast<long long>(Key.y), Tile.level, static_cast<long long>(Key.y), Other->level,
                                            Before.Num(), After.Num()));
            if (!bMixed)
                UE_LOG(LogTemp, Display, TEXT("GlobeEntryProbe: tiles -1,%lld and 0,%lld meet at the face edge at detail %d and %d, %d shared points"),
                       static_cast<long long>(Key.y), static_cast<long long>(Key.y), Tile.level, Other->level, Before.Num());
            bMixed = true;
        }
    const double TargetX = Leg == 1 ? GlobeEntryProbeOut : Start.x + GlobeEntryProbeBack;
    if (Leg == 1 && At.X >= TargetX)
    {
        Leg = 2;
        UE_LOG(LogTemp, Display, TEXT("GlobeEntryProbe: reached %s on face %d at %.1f s, riding back"), *At.ToString(), Face, Elapsed);
    }
    else if (Leg == 2 && At.X <= TargetX)
    {
        Leg = 3;
    }
    if (Leg < 3)
    {
        // Steer back onto the lane while riding along it.
        const FVector Ahead(TargetX - At.X, (Start.y - At.Y) * 4, 0);
        Self.AddMovementInput(Ahead.GetSafeNormal());
        return;
    }
    const UGlobeEntryProbe* Watcher = Peer->FindComponentByClass<UGlobeEntryProbe>();
    if (!bSawA || !bSawB || !bBackOnA)
        return Fail(FString::Printf(TEXT("rode out and back without crossing faces %d and %d (a %d, b %d, back %d)"), Region.faces.a,
                                    Region.faces.b, bSawA, bSawB, bBackOnA));
    if (RevisitedDiffer > 0)
        return Fail(FString::Printf(TEXT("%d tiles came back with different solids after unloading"), RevisitedDiffer));
    if (!bMixed)
        return Fail(TEXT("never saw tiles of different detail meet at the face edge"));
    if (Ground->PeakApplyMs() > Ground->ApplyBudgetMs())
        return Fail(FString::Printf(TEXT("a frame's tile applies took %.2f ms, over the %.1f ms budget"), Ground->PeakApplyMs(),
                                    Ground->ApplyBudgetMs()));
    if (Revisited == 0)
        return Fail(TEXT("no tile was unloaded and returned during the ride"));
    if (!Watcher || !Watcher->bPeerCrossed)
        return; // Keep waiting for the peer; the timeout fails it.
    const streaming::Stats S = Stream.stats();
    Pass(FString::Printf(TEXT("rode from face %d across the edge to face %d and back (gap %.1f to %.1f cm); mixed detail at the edge; ")
                             TEXT("%d tiles unloaded and returned with identical solids; watched the peer on face %d (gap %.1f to %.1f cm); ")
                             TEXT("resident %d of %d, evicted %llu; peak apply %.2f ms; snaps %d"),
                         Region.faces.a, Region.faces.b, LowestGap, HighestGap, Revisited, Region.faces.b, Watcher->LowestGap,
                         Watcher->HighestGap, int32(S.resident), int32(Stream.config().maxResident), static_cast<unsigned long long>(S.evicted),
                         Ground->PeakApplyMs(), Ground->Snaps()));
}

void UGlobeEntryProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    const UGlobeEntryFeature* Feature = GetWorld()->GetSubsystem<UGlobeEntryFeature>();
    const AGroundStreaming* Ground = AGroundStreaming::Find(GetWorld());
    const UGlobeEntryRider* Rider = Peer.FindComponentByClass<UGlobeEntryRider>();
    if (!Feature || !Feature->IsReady() || !Ground || !Ground->Streamer() || !Rider || !Rider->bPlaced)
        return;
    const FVector At = Peer.GetActorLocation();
    // Before the server's move reaches this client the peer may still be in the arena below.
    if (FVector2D::Distance(FVector2D(At), FVector2D(0, 0)) > 50000 || At.Z < Feature->GetRegion().settings.lift - 3000)
        return;
    // Simulated proxies smooth between server updates, so allow a looser band than the rider.
    if (!Track(*Ground, Peer, -12, 35, DeltaTime, false))
        return;
    const streaming::TileState* Tile = Ground->Streamer()->tile(streaming::tileAt(Ground->Streamer()->field(), At.X, At.Y));
    if (At.X > 1000 && Tile && Tile->hasCollision && !Peer.GetCharacterMovement()->IsFalling() &&
        Feature->GetRegion().ground->faceAt(At.X, At.Y) == Feature->GetRegion().faces.b)
        bPeerCrossed = true;
}
