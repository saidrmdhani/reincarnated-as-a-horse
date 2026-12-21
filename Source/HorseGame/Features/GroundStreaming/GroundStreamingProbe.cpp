#include "Features/GroundStreaming/GroundStreamingProbe.h"

#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/GroundStreaming/GroundStreamingActor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerState.h"
#include "Pasture.h"

namespace
{
AHorseRunner* StreamProbePeer(UWorld* World, const AHorseRunner& Self)
{
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (*It != &Self)
            return *It;
    return nullptr;
}

constexpr double StreamProbeHomeY = streamcourse::kProbeHomeY;

bool StreamProbeOnCourse(const genfield::Layout& L, const FVector& At, double Inset = 0)
{
    return At.X > L.originX + Inset && At.X < L.originX + L.patchesX * L.patchSize - Inset && At.Y > L.originY + Inset &&
           At.Y < L.originY + L.patchesY * L.patchSize - Inset;
}

// The course's outer 1.5 m fades to the arena floor; inside this inset only the course is ground.
constexpr double StreamProbeFloorInset = 300;
} // namespace

bool UGroundStreamingProbe::Track(const AGroundStreaming& Ground, AHorseRunner& Horse, double SinkLimit, double FloatLimit, float DeltaTime,
                                  bool bLocal)
{
    const streaming::Streamer* Stream = Ground.Streamer();
    if (!Stream)
        return true;
    const FVector At = Horse.GetActorLocation();
    if (!StreamProbeOnCourse(Stream->field().layout, At))
    {
        Falling = 0;
        return true;
    }
    const double Bottom = At.Z - Horse.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    const double Surface = Ground.SurfaceZ(At);
    // Through missing ground the horse would drop to the arena floor, up to a metre below.
    if (Bottom < Surface + SinkLimit - 20)
    {
        Fail(FString::Printf(TEXT("%s fell through the course to %.0f cm below its surface at %s"), *Horse.GetName(), Surface - Bottom,
                             *At.ToString()));
        return false;
    }
    if (Horse.GetCharacterMovement()->IsFalling())
    {
        Falling += DeltaTime;
        if (Falling > 1.0f)
        {
            Fail(FString::Printf(TEXT("%s fell for over a second on the course at %s"), *Horse.GetName(), *At.ToString()));
            return false;
        }
        return true;
    }
    Falling = 0;
    if (bLocal)
    {
        // This client's own horse is grounded: it must have streamed collision under it here, and
        // well inside the strip the floor it stands on must be the streamed ground.
        if (!Stream->canStand(At.X, At.Y))
        {
            Fail(FString::Printf(TEXT("%s is grounded where this client has no streamed collision at %s"), *Horse.GetName(),
                                 *At.ToString()));
            return false;
        }
        const FFindFloorResult& Floor = Horse.GetCharacterMovement()->CurrentFloor;
        if (Floor.bBlockingHit && StreamProbeOnCourse(Stream->field().layout, At, StreamProbeFloorInset) &&
            !Ground.Owns(Floor.HitResult.GetComponent()))
        {
            const AActor* Under = Floor.HitResult.GetActor();
            Fail(FString::Printf(TEXT("%s stands on %s instead of the streamed ground at %s"), *Horse.GetName(),
                                 Under ? *Under->GetName() : TEXT("nothing"), *At.ToString()));
            return false;
        }
    }
    // A simulated proxy can run ahead of this client's streaming, so the watcher measures the gap
    // only where this client has collision. During a reseed a tile keeps its old collision until
    // the new one arrives, and the new seed's surface is not what the horse stands on, so skip it.
    const streaming::TileState* Tile = Stream->tile(streaming::tileAt(Stream->field(), At.X, At.Y));
    if (!bLocal && (!Tile || !Tile->hasCollision))
        return true;
    if (Tile && Tile->hasCollision && Tile->collisionToken != Stream->token())
        return true;
    const double Gap = Bottom - Surface;
    LowestGap = FMath::Min(LowestGap, Gap);
    HighestGap = FMath::Max(HighestGap, Gap);
    ++GroundedSamples;
    if (Gap < SinkLimit || Gap > FloatLimit)
    {
        Fail(FString::Printf(TEXT("%s stood %.1f cm from the streamed surface at %s"), *Horse.GetName(), Gap, *At.ToString()));
        return false;
    }
    return true;
}

void UGroundStreamingProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    auto* Ground = AGroundStreaming::Find(GetWorld());
    auto* Peer = StreamProbePeer(GetWorld(), Self);
    if (!Ground || !Ground->Streamer() || !Peer)
    {
        if (Elapsed > 20)
            Fail(TEXT("ground streaming never started; enable GroundStreaming on every process"));
        return;
    }
    const genfield::Field& Field = Ground->Streamer()->field();
    if (Side == 0)
    {
        const APlayerState* Mine = Self.GetPlayerState();
        const APlayerState* Theirs = Peer->GetPlayerState();
        if (!Mine || !Theirs)
            return;
        Side = Mine->GetPlayerId() < Theirs->GetPlayerId() ? 1 : -1;
        Self.RequestGait(EHorseGait::Gallop);
        UE_LOG(LogTemp, Display, TEXT("GroundStreamingProbe: start at %s, riding %s first"), *Self.GetActorLocation().ToString(),
               Side > 0 ? TEXT("east") : TEXT("west"));
    }
    // The capsule rests about 2 cm above a level floor and up to about 6 cm above a 25 degree face.
    if (!Track(*Ground, Self, -3, 15, DeltaTime, true))
        return;

    const FVector At = Self.GetActorLocation();
    // Course.h holds the route, checked natively: Tools/check GroundStreaming/route.
    const probe::Point Aim = streamcourse::probeAim(Field, Leg, int(Side), At.X);
    const FVector2D Target = Leg < 6 ? FVector2D(Aim.x, Aim.y) : FVector2D(At);
    const FVector2D Offset = Target - FVector2D(At);
    if (Leg < 6 && Offset.Size() < 150)
    {
        if (Leg == 2)
        {
            // Reunite: wait in the middle until the peer is close.
            Waited += DeltaTime;
            if (FVector2D::Distance(FVector2D(Peer->GetActorLocation()), FVector2D(At)) > 700 && Waited < 30)
                return;
        }
        ++Leg;
        UE_LOG(LogTemp, Display, TEXT("GroundStreamingProbe: leg %d done at %.0f s"), Leg, Elapsed);
    }
    if (Leg < 6)
    {
        Self.AddMovementInput(FVector(Offset.X, Offset.Y, 0).GetSafeNormal());
        if (Self.GetVelocity().Size2D() < 100 && Elapsed > 3)
            Held += DeltaTime;
    }
    else
    {
        const streaming::Stats S = Ground->Streamer()->stats();
        const auto* Watcher = Peer->FindComponentByClass<UGroundStreamingProbe>();
        if (Watcher && Watcher->GroundedSamples > 0 && Peer->GetActorLocation().Y > StreamProbeHomeY - 400)
        {
            if (Ground->PeakApplyMs() > Ground->ApplyBudgetMs())
                return Fail(FString::Printf(TEXT("a frame's tile applies took %.2f ms, over the %.1f ms budget"), Ground->PeakApplyMs(),
                                            Ground->ApplyBudgetMs()));
            return Pass(FString::Printf(TEXT("rode out and back over streamed ground (gap %.1f to %.1f cm, held %.1f s, waited %.1f s); "
                                             "watched the peer (gap %.1f to %.1f cm); resident %d, evicted %llu, cancelled %llu; "
                                             "peak apply %.2f ms of %.1f ms; snaps %d"),
                                        LowestGap, HighestGap, Held, Waited, Watcher->LowestGap, Watcher->HighestGap, int32(S.resident),
                                        static_cast<unsigned long long>(S.evicted), static_cast<unsigned long long>(S.cancelled),
                                        Ground->PeakApplyMs(), Ground->ApplyBudgetMs(), Ground->Snaps()));
        }
    }
    if (Elapsed > 150)
        Fail(FString::Printf(TEXT("still on leg %d at %s after %.0f s"), Leg, *At.ToString(), Elapsed));
}

void UGroundStreamingProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    auto* Ground = AGroundStreaming::Find(GetWorld());
    if (!Ground)
        return;
    // Simulated proxies smooth between server updates, so allow a looser band than the rider.
    Track(*Ground, Peer, -12, 35, DeltaTime, false);
}
