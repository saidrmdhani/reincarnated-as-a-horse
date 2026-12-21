#include "Features/MeadowVista/MeadowVistaProbe.h"

#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/MeadowVista/MeadowVistaActor.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "Pasture.h"

namespace
{
AHorseRunner* VistaProbePeer(UWorld* World, const AHorseRunner& Self)
{
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (*It != &Self)
            return *It;
    return nullptr;
}

// The paddock fence the riders meet head on: its world X and the centres of its segments.
double VistaProbeFenceX(const AMeadowFarm& Farm, TArray<double>* SegmentsY = nullptr)
{
    double X = 0;
    for (const vista::Footprint& F : vista::farm(Farm.Placement()).footprints)
        if (F.solid && F.hy == vista::kFenceThickness / 2 && FMath::IsNearlyEqual(FMath::Fmod(F.yaw - Farm.Placement().yaw + 360, 180.0), 90.0))
        {
            X = F.x;
            if (SegmentsY)
                SegmentsY->Add(F.y);
        }
    if (SegmentsY)
        SegmentsY->Sort();
    return X;
}
} // namespace

bool UMeadowVistaProbe::Track(const AMeadowFarm& Farm, AHorseRunner& Horse, float DeltaTime)
{
    const double FenceX = VistaProbeFenceX(Farm);
    const FVector At = Horse.GetActorLocation();
    FarthestX = FMath::Max(FarthestX, At.X);
    if (FarthestX > FenceX)
    {
        Fail(FString::Printf(TEXT("%s passed through the fence at X %.0f (fence %.0f)"), *Horse.GetName(), FarthestX, FenceX));
        return false;
    }
    const bool bNear = At.X > FenceX - 200;
    StillFor = bNear && Horse.GetVelocity().Size2D() < 40 ? StillFor + DeltaTime : 0;
    if (!bStopped && StillFor > 0.5)
    {
        bStopped = true;
        StopX = At.X;
    }
    return true;
}

void UMeadowVistaProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    AMeadowFarm* Farm = AMeadowFarm::Find(GetWorld());
    AHorseRunner* Peer = VistaProbePeer(GetWorld(), Self);
    if (!Farm || !Farm->IsBuilt() || !Peer)
    {
        if (Elapsed > 20)
            Fail(TEXT("the farm never appeared; enable MeadowFarm on every process"));
        return;
    }
    TArray<double> Segments;
    const double FenceX = VistaProbeFenceX(*Farm, &Segments);
    if (!bLaneChosen)
    {
        const APlayerState* Mine = Self.GetPlayerState();
        const APlayerState* Theirs = Peer->GetPlayerState();
        if (!Mine || !Theirs || Segments.Num() < 3)
            return;
        // Two neighbouring segments, chosen the same way on every client.
        LaneY = Segments[Mine->GetPlayerId() < Theirs->GetPlayerId() ? 1 : 2];
        bLaneChosen = true;
        Self.RequestGait(EHorseGait::Gallop);
        UE_LOG(LogTemp, Display, TEXT("MeadowVistaProbe: riding at the fence X %.0f in lane Y %.0f"), FenceX, LaneY);
    }
    if (!Track(*Farm, Self, DeltaTime))
        return;
    if (!bStopped)
    {
        const FVector At = Self.GetActorLocation();
        Self.AddMovementInput(FVector(300, LaneY - At.Y, 0).GetSafeNormal());
    }
    else
    {
        // Match the oriented body swept by RidingMovement (Tools/check MeadowVista).
        const double Expected = vista::fenceStopX(FenceX, Self.GetActorForwardVector().X, Self.GetActorRightVector().X);
        if (StopX < Expected - 20 || StopX > Expected + 3)
            return Fail(FString::Printf(TEXT("stopped at X %.1f, expected the fence face to stop the body at %.1f"), StopX, Expected));
        // Compare against the server time the farm itself applied, so tick order between this probe
        // and the farm can't make the check flaky. The logged pair lets a session compare clients:
        // every client must log the same angle for the same server time.
        const double Time = Farm->FanAppliedAt();
        if (Time < 0)
        {
            // The fan has not ticked yet; a fan that never ticks still times out.
            if (Elapsed > 40)
                Fail(TEXT("the fan never took a server time"));
            return;
        }
        // The farm must turn from the replicated server clock, not a local one: the time it applied
        // is at most a frame behind this client's own view of server time (0.25 s allows a hitch).
        const AGameStateBase* State = GetWorld()->GetGameState();
        const double Now = State ? State->GetServerWorldTimeSeconds() : -1;
        const double Lag = Now - Time;
        if (!State || Lag < -0.001 || Lag > FMath::Max(2.0 * GetWorld()->GetDeltaSeconds(), 0.25))
            return Fail(FString::Printf(TEXT("the fan applied server time %.4f, but this client's server time is %.4f"), Time, Now));
        const double Want = vista::fanDegrees(Time, Farm->WindInput());
        double Off = FMath::Abs(Farm->FanDegrees() - Want);
        Off = FMath::Min(Off, 360 - Off);
        UE_LOG(LogTemp, Display, TEXT("MeadowVistaProbe: fan %.3f deg at server time %.4f (expected %.3f)"), Farm->FanDegrees(), Time, Want);
        // Same time in, same angle out; only float rounding of the rotator may differ.
        if (Off > 0.05)
            return Fail(FString::Printf(TEXT("fan at %.3f degrees, its own server time %.4f says %.3f"), Farm->FanDegrees(), Time, Want));
        if (const int32 Suns = MeadowVistaArt::ActiveSuns(GetWorld()); Suns != 1)
            return Fail(FString::Printf(TEXT("%d directional lights are active"), Suns));
        for (TActorIterator<AMeadowBackdrop> It(GetWorld()); It; ++It)
        {
            TInlineComponentArray<UPrimitiveComponent*> Parts(*It);
            for (const UPrimitiveComponent* Part : Parts)
                if (Part->IsCollisionEnabled())
                    return Fail(TEXT("the backdrop has collision"));
        }
        const auto* Watcher = Peer->FindComponentByClass<UMeadowVistaProbe>();
        if (Watcher && Watcher->StoppedAtFence())
            return Pass(FString::Printf(TEXT("stopped at the fence face (X %.1f, expected %.1f) and watched the peer stop at X %.1f; fan within %.1f deg; one sun"),
                                        StopX, Expected, Watcher->StopX, Off));
    }
    if (Elapsed > 40)
        Fail(FString::Printf(TEXT("no result after %.0f s: stopped %d at X %.0f"), Elapsed, bStopped, Self.GetActorLocation().X));
}

void UMeadowVistaProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    if (AMeadowFarm* Farm = AMeadowFarm::Find(GetWorld()); Farm && Farm->IsBuilt())
        Track(*Farm, Peer, DeltaTime);
}
