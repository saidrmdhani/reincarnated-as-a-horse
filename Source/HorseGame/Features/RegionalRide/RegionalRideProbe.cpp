#include "Features/RegionalRide/RegionalRideProbe.h"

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
AHorseRunner* PeerOf(UWorld* World, const AHorseRunner& Self)
{
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (*It != &Self) return *It;
    return nullptr;
}

void LogStreamStats(const TCHAR* Phase, const streaming::Stats& S)
{
    UE_LOG(LogTemp, Display, TEXT("RegionalRideProbe: %s resident %d pending %d collision tiles %d bodies %d evicted %llu"), Phase,
           int32(S.resident), int32(S.pending()), int32(S.collisionTiles), int32(S.collisionBodies), static_cast<unsigned long long>(S.evicted));
}
}

bool URegionalRideProbe::CheckGround(const AGroundStreaming& Ground, AHorseRunner& Horse, float DeltaTime)
{
    const streaming::Streamer* Stream = Ground.Streamer();
    const FVector At = Horse.GetActorLocation();
    if (Horse.GetCharacterMovement()->IsFalling())
    {
        Falling += DeltaTime;
        if (Falling > 1.0f) { Fail(TEXT("horse fell for more than a second on the regional ride")); return false; }
        return true;
    }
    Falling = 0;
    if (!Stream->canStand(At.X, At.Y)) { Fail(TEXT("horse stands where this client has no streamed collision")); return false; }
    const FFindFloorResult& Floor = Horse.GetCharacterMovement()->CurrentFloor;
    const UPrimitiveComponent* Under = Floor.HitResult.GetComponent();
    if (Floor.bBlockingHit && (!Ground.Owns(Under) || !Cast<UProceduralMeshComponent>(Under)))
    {
        Fail(FString::Printf(TEXT("horse stands on %s instead of streamed ground"), Under ? *Under->GetName() : TEXT("nothing")));
        return false;
    }
    const double Gap = At.Z - Horse.GetCapsuleComponent()->GetScaledCapsuleHalfHeight() - Ground.SurfaceZ(At);
    if (Gap < -3 || Gap > 15) { Fail(FString::Printf(TEXT("horse is %.1f cm from streamed ground"), Gap)); return false; }
    return true;
}

void URegionalRideProbe::Remember(const AGroundStreaming& Ground)
{
    const streaming::Streamer& Stream = *Ground.Streamer();
    for (const auto& [Key, Tile] : Stream.tiles())
    {
        if (!Tile.hasCollision) continue;
        if (Tile.collisionToken != Stream.token()) { Fail(TEXT("resident tile has stale collision")); return; }
        const FIntPoint Point(int32(Key.x), int32(Key.y));
        if (const uint64* Old = Checksums.Find(Point))
        {
            if (Unloaded.Remove(Point)) { ++Returns; Changed += *Old != Tile.checksum; }
        }
        else Checksums.Add(Point, Tile.checksum);
    }
    for (const auto& [Point, Sum] : Checksums)
    {
        const streaming::TileState* Tile = Stream.tile({Point.X, Point.Y});
        if (!Tile || !Tile->hasCollision) Unloaded.Add(Point);
    }
}

void URegionalRideProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    const UGlobeEntryFeature* Feature = GetWorld()->GetSubsystem<UGlobeEntryFeature>();
    const AGroundStreaming* Ground = AGroundStreaming::Find(GetWorld());
    const UGlobeEntryRider* Rider = Self.FindComponentByClass<UGlobeEntryRider>();
    AHorseRunner* Peer = PeerOf(GetWorld(), Self);
    if (Elapsed > 85) return Fail(FString::Printf(TEXT("ride timed out on leg %d"), Leg));
    if (Feature && Feature->IsRefused()) return Fail(TEXT("client refused region"));
    if (!Feature || !Feature->IsReady() || !Feature->GetFord() || !Ground || !Ground->Streamer() || !Rider || !Rider->bPlaced || !Peer) return;
    const globeentry::Start* Start = GlobeEntryArt::StartFor(Feature->GetRegion(), Rider->Slot);
    if (!Start) return;
    const FVector At = Self.GetActorLocation();
    if (Leg == 0)
    {
        const bool bAtStart = FVector2D::Distance(FVector2D(At), FVector2D(Start->x, Start->y)) < 300;
        if (bAtStart && !CheckGround(*Ground, Self, DeltaTime)) return;
        Settled = bAtStart && !Self.GetCharacterMovement()->IsFalling() ? Settled + DeltaTime : 0;
        if (Settled < 0.5f) return;
        LogStreamStats(TEXT("before"), Ground->Streamer()->stats());
        Self.RequestGait(EHorseGait::Gallop);
        Leg = 1;
    }
    if (!CheckGround(*Ground, Self, DeltaTime)) return;
    Remember(*Ground);
    if (Changed) return Fail(FString::Printf(TEXT("%d tiles returned with changed solids"), Changed));
    const double Back = Start->x + 1000;
    const bool bOut = Leg == 1 || Leg == 3;
    const double Target = bOut ? 4000 : Back;
    if (Leg <= 4 && ((bOut && At.X >= Target) || (!bOut && At.X <= Target)))
    {
        ++Leg;
        LogStreamStats(*FString::Printf(TEXT("leg %d"), Leg - 1), Ground->Streamer()->stats());
    }
    if (Leg <= 4)
    {
        const double Next = (Leg == 1 || Leg == 3) ? 4000 : Back;
        // Follow the ford's shifted approach, fading back to the start lane at the layout edge.
        const stream::Ground& Ford = *Feature->GetFord();
        const double Patch = Ford.layout().patchSize;
        const double Fade = genfield::detail::smoothstep(Patch * 0.9, Patch * 1.78, FMath::Abs(At.X));
        const double Lane = Start->y + Ford.fordY() * (1 - Fade);
        Self.AddMovementInput(FVector(Next - At.X, (Lane - At.Y) * 4, 0).GetSafeNormal());
        return;
    }
    const URegionalRideProbe* Watcher = Peer->FindComponentByClass<URegionalRideProbe>();
    if (!Watcher || !Watcher->bPeerOut || !Watcher->bPeerBack) return;
    if (!Returns) return Fail(TEXT("no unloaded tile returned during the rides"));
    const auto S = Ground->Streamer()->stats();
    LogStreamStats(TEXT("after"), S);
    Pass(FString::Printf(TEXT("two out-and-back rides; peer seen across and back; %d matching tile returns; resident %d, pending %d, bodies %d"),
                         Returns, int32(S.resident), int32(S.pending()), int32(S.collisionBodies)));
}

void URegionalRideProbe::Watch(AHorseRunner& Peer, float)
{
    const UGlobeEntryFeature* Feature = GetWorld()->GetSubsystem<UGlobeEntryFeature>();
    const UGlobeEntryRider* Rider = Peer.FindComponentByClass<UGlobeEntryRider>();
    if (!Feature || !Feature->IsReady() || !Rider || !Rider->bPlaced) return;
    const FVector At = Peer.GetActorLocation();
    if (At.X > 1000) bPeerOut = true;
    if (bPeerOut && At.X < -1000) bPeerBack = true;
}
