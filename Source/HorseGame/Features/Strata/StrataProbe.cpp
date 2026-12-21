#include "Features/Strata/StrataProbe.h"

#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/Strata/StrataActor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerState.h"
#include "Pasture.h"

namespace
{
AHorseRunner* StrataProbePeer(UWorld* World, const AHorseRunner& Self)
{
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (*It != &Self)
            return *It;
    return nullptr;
}

constexpr double StrataProbeReach = 60;   // A waypoint counts as reached within this distance.
constexpr double StrataProbeLane = 70;    // Each rider keeps to its own side of the track.
} // namespace

bool UStrataFaultProbe::Track(const AGenerationField& Field, AHorseRunner& Horse, double SinkLimit, double FloatLimit)
{
    const FVector At = Horse.GetActorLocation();
    if (Horse.GetCharacterMovement()->IsFalling())
        return true;
    const genfield::Layout& L = Field.Definition().layout;
    const bool bOnField = At.X > L.originX && At.X < L.originX + L.patchesX * L.patchSize && At.Y > L.originY &&
                          At.Y < L.originY + L.patchesY * L.patchSize;
    // A capsule perched on the scarp's edge stands on the edge, not on the ground under its centre.
    if (!bOnField || FMath::Abs(At.X - (L.originX + strata::kSceneScarpU)) < 150)
        return true;
    const double Gap = At.Z - Horse.GetCapsuleComponent()->GetScaledCapsuleHalfHeight() - Field.SurfaceZ(At);
    LowestGap = FMath::Min(LowestGap, Gap);
    HighestGap = FMath::Max(HighestGap, Gap);
    if (Gap < SinkLimit || Gap > FloatLimit)
    {
        Fail(FString::Printf(TEXT("%s stood %.1f cm from the built ground at (%.0f, %.0f), allowed %.0f to %.0f"), *Horse.GetName(), Gap, At.X, At.Y,
                             SinkLimit, FloatLimit));
        return false;
    }
    return true;
}

void UStrataFaultProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    AGenerationField* Field = AGenerationField::Find(GetWorld());
    const UStrataFeature* Strata = GetWorld()->GetSubsystem<UStrataFeature>();
    const AStrataSite* Site = AStrataSite::Find(GetWorld());
    AHorseRunner* Peer = StrataProbePeer(GetWorld(), Self);
    if (!Field || !Field->IsBuilt() || !Strata || !Strata->IsReady() || !Site || !Site->IsCovered() || !Peer)
    {
        if (Elapsed > 40)
            Fail(TEXT("the generation field never built with strata and its cover"));
        return;
    }
    if (!Strata->DigestMatches())
    {
        if (Elapsed > 40)
            Fail(FString::Printf(TEXT("this client's strata digest %016llx never matched the server's %016llx"), Strata->GetLocalDigest(),
                                 Site->GetServerDigest()));
        return;
    }
    if (!Site->CoverMatches())
    {
        if (Elapsed > 40)
            Fail(FString::Printf(TEXT("this client's strata solids %016llx never matched the server's %016llx"), Site->SolidDigest(),
                                 Site->GetServerCoverDigest()));
        return;
    }
    const strata::Ground& G = *Strata->GetGround();
    const strata::Design& D = G.design();
    if (!D.fixedFault)
        return Fail(TEXT("the probe needs the fault scene: add -StrataFault on every process"));
    const genfield::Layout& L = Field->Definition().layout;
    const double ScarpX = L.originX + strata::kSceneScarpU;
    auto TrackY = [&](double X) { return L.originY + genfield::detail::pathCentre(L, X - L.originX); };
    if (Next == INDEX_NONE)
    {
        const APlayerState* Mine = Self.GetPlayerState();
        const APlayerState* Theirs = Peer->GetPlayerState();
        if (!Mine || !Theirs)
            return;
        bDescender = Mine->GetPlayerId() < Theirs->GetPlayerId();
        if (bDescender)
        {
            const double Lane = StrataProbeLane;
            Route = {FVector2D(L.originX - 150, TrackY(L.originX) + Lane), FVector2D(ScarpX - 700, TrackY(ScarpX - 700) + Lane),
                     FVector2D(ScarpX + 800, TrackY(ScarpX + 800) + Lane)};
        }
        else
        {
            // Round the fixture on the arena floor, in on the low side along the track, then at the scarp.
            const double Lane = -StrataProbeLane, FarX = L.originX + L.patchesX * L.patchSize + 400;
            Route = {FVector2D(L.originX - 300, L.originY - 500), FVector2D(FarX, L.originY - 500), FVector2D(FarX, TrackY(FarX - 400) + Lane),
                     FVector2D(ScarpX - 600, TrackY(ScarpX) + Lane)};
        }
        Next = 0;
        Self.RequestGait(EHorseGait::Gallop);
    }
    if (!Track(*Field, Self, -4, 16))
        return;
    const FVector At = Self.GetActorLocation();
    const double Bottom = At.Z - Self.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    const bool bGrounded = !Self.GetCharacterMovement()->IsFalling();
    const bool bInLane = FMath::Abs(At.Y - TrackY(At.X)) < 200;
    if (bGrounded && bInLane && At.X > ScarpX - 500 && At.X < ScarpX - 150)
        HighZ += Bottom, ++HighSamples;
    if (bGrounded && bInLane && At.X > ScarpX + 200 && At.X < ScarpX + 700)
        LowZ += Bottom, ++LowSamples;
    if (Next < Route.Num())
    {
        const FVector2D To = Route[Next];
        const FVector2D Here(At.X, At.Y);
        // The climber's last waypoint is beyond the scarp: it is never reached, only pushed towards.
        const bool bLast = !bDescender && Next == Route.Num() - 1;
        if (!bLast && FVector2D::Distance(Here, To) < StrataProbeReach)
        {
            ++Next;
            if (Next == Route.Num() - 1)
                Self.RequestGait(EHorseGait::Trot);
        }
        else
            Self.AddMovementInput(FVector((To - Here).GetSafeNormal(), 0));
    }
    const double Ground = genfield::surfaceHeight(Field->Definition(), ScarpX - 300, TrackY(ScarpX)) -
                          genfield::surfaceHeight(Field->Definition(), ScarpX + 300, TrackY(ScarpX));
    if (FMath::Abs(Ground - D.faultThrow) > 1)
        return Fail(FString::Printf(TEXT("the built ground steps %.1f cm at the scarp, but the history's throw is %.1f cm"), Ground, D.faultThrow));
    if (bDescender)
    {
        if (Next < Route.Num())
        {
            if (Elapsed > 60)
                Fail(FString::Printf(TEXT("descender stuck at waypoint %d of %d at %s"), Next, Route.Num(), *At.ToCompactString()));
            return;
        }
        if (HighSamples < 5 || LowSamples < 5)
            return Fail(FString::Printf(TEXT("descender sampled the block %d times and the floor %d times"), HighSamples, LowSamples));
        const double Drop = HighZ / HighSamples - LowZ / LowSamples;
        if (FMath::Abs(Drop - D.faultThrow) > 12)
            return Fail(FString::Printf(TEXT("dropped %.1f cm over the scarp, but the throw is %.1f cm"), Drop, D.faultThrow));
        return Pass(FString::Printf(TEXT("descended the scarp: dropped %.1f cm, throw %.1f cm, built step %.1f cm; footing %.1f to %.1f cm; digest %016llx and solids %016llx match"),
                                    Drop, D.faultThrow, Ground, LowestGap, HighestGap, Strata->GetLocalDigest(), Site->SolidDigest()));
    }
    // The climber: once on the low side heading for the scarp, it must stop short of it.
    if (Next < Route.Num() - 1)
    {
        if (Elapsed > 60)
            Fail(FString::Printf(TEXT("climber stuck at waypoint %d of %d at %s"), Next, Route.Num(), *At.ToCompactString()));
        return;
    }
    const double Radius = Self.GetCapsuleComponent()->GetScaledCapsuleRadius(); // lint-ok: capsule-as-body the stall margin is the capsule meeting the scarp face
    if (At.X < ScarpX - 40)
        return Fail(FString::Printf(TEXT("climbed a %.0f cm scarp: reached X %.0f, the scarp is at %.0f"), D.faultThrow, At.X, ScarpX));
    ClosestToScarp = FMath::Min(ClosestToScarp, At.X - ScarpX);
    StillFor = Self.GetVelocity().X > -40 && At.X < ScarpX + Radius + 250 ? StillFor + DeltaTime : 0;
    if (StillFor > 1.0f)
    {
        // The client's own collision: a capsule sweep towards the scarp must hit the field's ground.
        FHitResult Hit;
        const UCapsuleComponent* Capsule = Self.GetCapsuleComponent();
        FCollisionQueryParams Query(TEXT("StrataProbeScarp"), false, &Self);
        const bool bHit = GetWorld()->SweepSingleByChannel(Hit, At, At - FVector(200, 0, 0), FQuat::Identity, ECC_Pawn,
                                                           FCollisionShape::MakeCapsule(Capsule->GetScaledCapsuleRadius() * 0.9f, // lint-ok: capsule-as-body checks the movement capsule hits the ground
                                                                                        Capsule->GetScaledCapsuleHalfHeight() * 0.5f),
                                                           Query);
        if (!bHit || Hit.GetActor() != Field)
            return Fail(FString::Printf(TEXT("stopped at X %.0f, but this client's sweep towards the scarp hit %s"), At.X,
                                        bHit && Hit.GetActor() ? *Hit.GetActor()->GetName() : TEXT("nothing")));
        if (LowSamples < 3)
            return Fail(TEXT("stopped before reaching the low side of the scarp"));
        const double Floor = LowZ / LowSamples;
        if (FMath::Abs(Bottom - Floor) > 20)
            return Fail(FString::Printf(TEXT("stopped %.1f cm above the low side: it climbed part of the scarp"), Bottom - Floor));
        return Pass(FString::Printf(TEXT("stopped by the scarp from the low side at %.0f cm from its line (radius %.0f); sweep hit the field; built step %.1f cm, throw %.1f cm; digest %016llx and solids %016llx match"),
                                    At.X - ScarpX, Radius, Ground, D.faultThrow, Strata->GetLocalDigest(), Site->SolidDigest()));
    }
    if (Elapsed > 70)
        Fail(FString::Printf(TEXT("climber never settled at the scarp; closest %.0f cm, at %s"), ClosestToScarp, *At.ToCompactString()));
}

void UStrataFaultProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    const AGenerationField* Field = AGenerationField::Find(GetWorld());
    const UStrataFeature* Strata = GetWorld()->GetSubsystem<UStrataFeature>();
    if (Field && Field->IsBuilt() && Strata && Strata->IsReady())
        Track(*Field, Peer, -15, 40); // Remote horses are interpolated: looser bounds.
}
