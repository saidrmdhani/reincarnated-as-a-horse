#include "Features/WoodlandCover/WoodlandCoverProbe.h"

#include "Foundation/HorseRules.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/WoodlandCover/WoodlandCoverActor.h"
#include "GameFramework/PlayerState.h"
#include "Pasture.h"

namespace
{
AHorseRunner* WoodlandProbePeer(UWorld* World, const AHorseRunner& Self)
{
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (*It != &Self)
            return *It;
    return nullptr;
}

constexpr double WoodlandProbeEndU = 1650; // Past the gateway, on the hill.
// An old fir's trunk is about 34 cm in radius; a horse whose centre comes this close went into it.
constexpr double WoodlandProbeInsideTrunk = 30;
constexpr double WoodlandProbeTrunkRadius = 34;
// Stopped against a fir: in contact (trunk radius plus the horse's head-on body reach, plus this slack),
// moving toward or away from its centre slower than this, for this long. Sliding slowly along the
// bark doesn't count against a stop, but galloping on past a fir after the gap is no stop either.
constexpr double WoodlandProbeContactSlack = 40, WoodlandProbeStillSpeed = 40, WoodlandProbeStillSeconds = 1;
constexpr double WoodlandProbeSlideSpeed = 150;
} // namespace

bool UWoodlandCoverProbe::Track(const AWoodlandCover& Woods, const AHorseRunner& Horse, float DeltaTime)
{
    const FVector At = Horse.GetActorLocation();
    const double Speed = Horse.GetVelocity().Size2D();
    const TArray<FVector>& Firs = Woods.LandmarkLocations();
    const double Contact = WoodlandProbeTrunkRadius + horse::headOnReach() + WoodlandProbeContactSlack;
    bool bPressed = false;
    for (int32 I = 0; I < Firs.Num(); ++I)
    {
        // Passing a fir: crossing the line through its trunk, within 6 m of it to the side.
        if (PreviousX < Firs[I].X && At.X >= Firs[I].X && FMath::Abs(At.Y - Firs[I].Y) < 600)
            Passed.AddUnique(Woods.LandmarkIds()[I]);
        if (FMath::Abs(At.X - Firs[I].X) < 250)
            SlowestInGap = FMath::Min(SlowestInGap, Speed);
        const double Distance = FVector::Dist2D(At, Firs[I]);
        ClosestToFir = FMath::Min(ClosestToFir, Distance);
        if (Distance < Contact)
        {
            const double Inward = FVector::DotProduct(Horse.GetVelocity(), (Firs[I] - At).GetSafeNormal2D());
            bPressed |= FMath::Abs(Inward) < WoodlandProbeStillSpeed && Speed < WoodlandProbeSlideSpeed;
        }
    }
    PreviousX = At.X;
    if (ClosestToFir < WoodlandProbeInsideTrunk)
    {
        Fail(FString::Printf(TEXT("%s came %.0f cm from an old fir's centre: its trunk did not block"), *Horse.GetName(), ClosestToFir));
        return false;
    }
    // Only after the gallop through the gap: the ride back is the one that should end at a trunk.
    StillSeconds = bDone || ThroughTheGap() ? (bPressed ? StillSeconds + DeltaTime : 0) : 0;
    bStoppedAtFir |= StillSeconds >= WoodlandProbeStillSeconds;
    return true;
}

void UWoodlandCoverProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    auto* Field = AGenerationField::Find(GetWorld());
    auto* Woods = AWoodlandCover::Find(GetWorld());
    auto* Peer = WoodlandProbePeer(GetWorld(), Self);
    if (!Field || !Field->IsBuilt() || !Woods || !Woods->IsBuilt() || !Peer)
    {
        if (Elapsed > 20)
            Fail(TEXT("the field or woodland never appeared; enable GenerationField and WoodlandCover on every process"));
        return;
    }
    if (Woods->LandmarkIds().Num() != 2)
        return Fail(FString::Printf(TEXT("expected the two landmark firs, found %d"), Woods->LandmarkIds().Num()));
    const genfield::Layout& Layout = Field->Definition().layout;
    const double U = Self.GetActorLocation().X - Layout.originX, V = Self.GetActorLocation().Y - Layout.originY;
    if (Lane == 0)
    {
        const APlayerState* Mine = Self.GetPlayerState();
        const APlayerState* Theirs = Peer->GetPlayerState();
        if (!Mine || !Theirs)
            return;
        Lane = Mine->GetPlayerId() < Theirs->GetPlayerId() ? -60 : 60;
        Self.RequestGait(EHorseGait::Gallop);
    }
    if (!Track(*Woods, Self, DeltaTime))
        return;
    if (!bDone && U >= WoodlandProbeEndU)
    {
        bDone = true;
        FString Ids;
        for (uint64 Id : Passed)
            Ids += FString::Printf(TEXT("%s%016llx"), Ids.IsEmpty() ? TEXT("") : TEXT(","), Id);
        UE_LOG(LogTemp, Display, TEXT("WoodlandCoverProbe: passed old firs %s, slowest %.0f cm/s in the gap"), *Ids, SlowestInGap);
        if (!ThroughTheGap())
            return Fail(FString::Printf(TEXT("passed %d of the two old firs"), Passed.Num()));
        if (SlowestInGap < 0.6 * AHorseRunner::GaitSpeed(EHorseGait::Gallop))
            return Fail(FString::Printf(TEXT("slowed to %.0f cm/s between the firs"), SlowestInGap));
        // Turn back into the old fir on this rider's side of the path, so the two never collide.
        const TArray<FVector>& Firs = Woods->LandmarkLocations();
        for (int32 I = 0; I < Firs.Num(); ++I)
        {
            const double FirU = Firs[I].X - Layout.originX, FirV = Firs[I].Y - Layout.originY;
            if ((FirV - genfield::detail::pathCentre(Layout, FirU)) * Lane > 0)
                TargetFir = I;
        }
        if (TargetFir == INDEX_NONE)
            return Fail(TEXT("no old fir on this rider's side of the path"));
        PushFrom = Self.GetActorLocation();
        Self.RequestGait(EHorseGait::Trot);
    }
    if (!bDone)
        Self.AddMovementInput(FVector(250, genfield::detail::pathCentre(Layout, U) + Lane - V, 0).GetSafeNormal());
    else if (!bStoppedAtFir)
    {
        // Keep re-aiming at the trunk's centre: only its collision can hold the horse back. A horse
        // that slides around the bark and ends up beyond the fir, seen along the original push, was
        // not stopped by it.
        const FVector Fir = Woods->LandmarkLocations()[TargetFir];
        const FVector Push = (Fir - PushFrom).GetSafeNormal2D();
        if (FVector::DotProduct(Self.GetActorLocation() - Fir, Push) > 0)
            return Fail(TEXT("slid around the old fir instead of stopping against its trunk"));
        Self.AddMovementInput((Fir - Self.GetActorLocation()).GetSafeNormal2D());
    }
    else
    {
        // Server corrections alone can stop a client that lacks the trunk, so this client must also
        // find the trunk itself: its own capsule, swept toward the fir, hits the cover's collision.
        const FVector From = Self.GetActorLocation();
        const FVector Fir = Woods->LandmarkLocations()[TargetFir];
        const FVector To = From + (FVector(Fir.X, Fir.Y, From.Z) - From).GetSafeNormal2D() * 150;
        const UCapsuleComponent* Capsule = Self.GetCapsuleComponent();
        FCollisionQueryParams Query(TEXT("WoodlandCoverProbe"), false, &Self);
        FHitResult Hit;
        const bool bHit = GetWorld()->SweepSingleByChannel(Hit, From, To, FQuat::Identity, Capsule->GetCollisionObjectType(),
                                                          FCollisionShape::MakeCapsule(Capsule->GetScaledCapsuleRadius(), // lint-ok: capsule-as-body sweeps the movement capsule on purpose
                                                                                       Capsule->GetScaledCapsuleHalfHeight()),
                                                          Query);
        if (!bHit || Hit.GetActor() != Woods)
            return Fail(FString::Printf(TEXT("stopped near an old fir, but this client's own sweep toward it hit %s"),
                                        bHit && Hit.GetActor() ? *Hit.GetActor()->GetName() : TEXT("nothing")));
        const auto* Watcher = Peer->FindComponentByClass<UWoodlandCoverProbe>();
        if (Watcher && Watcher->ThroughTheGap() && Watcher->StoppedAtFir())
            return Pass(FString::Printf(TEXT("both riders went between the old firs and stopped against one, closest %.0f cm from its centre; %d solid trunks and logs"),
                                        ClosestToFir, Woods->SolidCount()));
    }
    if (Elapsed > 70)
        Fail(FString::Printf(TEXT("at field (%.0f, %.0f) after %.0f s, passed %d firs, %s at a fir"), U, V, Elapsed, Passed.Num(),
                             bStoppedAtFir ? TEXT("stopped") : TEXT("not stopped")));
}

void UWoodlandCoverProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    if (const auto* Woods = AWoodlandCover::Find(GetWorld()); Woods && Woods->IsBuilt())
        Track(*Woods, Peer, DeltaTime);
}
