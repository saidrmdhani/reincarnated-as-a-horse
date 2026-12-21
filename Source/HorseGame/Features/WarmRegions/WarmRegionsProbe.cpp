#include "Features/WarmRegions/WarmRegionsProbe.h"

#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/Succession/SuccessionActor.h"
#include "Features/WarmRegions/WarmRegionsActor.h"
#include "GameFramework/PlayerState.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Pasture.h"
#include "UnrealClient.h"

namespace
{
AHorseRunner* WarmRegionsProbePeer(UWorld* World, const AHorseRunner& Self)
{
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (*It != &Self)
            return *It;
    return nullptr;
}

// With -WarmRegionsViews on a rendered client, saves what the gameplay camera sees.
void WarmRegionsProbeCapture(int32 Role, const TCHAR* Name)
{
    if (!FApp::CanEverRender() || !FParse::Param(FCommandLine::Get(), TEXT("WarmRegionsViews")))
        return;
    const FString Dir = FPaths::ProjectDir() / TEXT("ValidationCaptures/Local/WarmRegions");
    IFileManager::Get().MakeDirectory(*Dir, true);
    FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(Dir / FString::Printf(TEXT("Role%d-%s"), Role, Name)), false, false);
}

// The trail's centre at a field-local U, in world space.
FVector2D WarmRegionsProbeTrail(const genfield::Layout& L, double U)
{
    return FVector2D(L.originX + U, L.originY + genfield::detail::pathCentre(L, U));
}
} // namespace

void UWarmRegionsProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    UWorld* World = GetWorld();
    auto* Field = AGenerationField::Find(World);
    auto* Surface = ASuccession::Find(World);
    auto* Warm = AWarmRegions::Find(World);
    auto* Peer = WarmRegionsProbePeer(World, Self);
    if (!Field || !Field->IsBuilt() || !Surface || !Surface->MatchesAuthority() || !Warm || !Warm->MatchesAuthority() || !Warm->Ride() || !Peer)
    {
        if (Role < 0 && Elapsed > 60)
            Fail(FString::Printf(TEXT("the warm regions never matched the server (field %d, succession %d, warm %d built %d, plan %016llx vs %016llx, ride %016llx vs %016llx); enable GenerationField, Succession and WarmRegions on every process"),
                                 Field && Field->IsBuilt(), Surface && Surface->MatchesAuthority(), Warm != nullptr, Warm && Warm->IsBuilt(),
                                 Warm ? (unsigned long long)Warm->PlanDigest() : 0ull, Warm ? (unsigned long long)Warm->AuthorityDigest() : 0ull,
                                 Warm ? (unsigned long long)Warm->RideDigest() : 0ull, Warm ? (unsigned long long)Warm->AuthorityRide() : 0ull));
        return;
    }
    const warm::Ride& Ride = *Warm->Ride();
    const genfield::Layout& L = Field->Definition().layout;
    if (Role < 0)
    {
        const APlayerState* Mine = Self.GetPlayerState();
        const APlayerState* Theirs = Peer->GetPlayerState();
        if (!Mine || !Theirs)
            return;
        Role = Mine->GetPlayerId() < Theirs->GetPlayerId() ? 0 : 1;
        PhaseStart = Elapsed;
        UE_LOG(LogTemp, Display, TEXT("WarmRegionsProbe: role %d, plan %016llx, %d rock solids"), Role, (unsigned long long)Warm->PlanDigest(), Warm->SolidCount());
        if (Role == 0)
        {
            if (Ride.springs().empty() || Ride.splitRocks().empty())
                return Fail(TEXT("the ride has no spring and split rock: run it on -FieldPatches=4x1 with the default planet"));
            const warm::Spring& S = Ride.springs().front();
            if (Ride.climate(S.x).spring < 0.5)
                return Fail(FString::Printf(TEXT("the spring at (%.0f, %.0f) stands where the planet has no spring (%.2f)"), S.x, S.y, Ride.climate(S.x).spring));
            // Along the trail to beside the split rock, then up the seep line into the hollow.
            const warm::SplitRock& K = Ride.splitRocks().front();
            Route = {WarmRegionsProbeTrail(L, 150), WarmRegionsProbeTrail(L, K.x - L.originX - 250), FVector2D(S.trailX, S.trailY),
                     FVector2D(S.x - 0.25 * S.pool, S.y)};
        }
        else
        {
            // No dry patch holds water: wherever the planet's spring weight stays under 0.5, there
            // is no spring and not one pool sample.
            for (const warm::PatchWarm& P : Warm->Plans())
            {
                double Wettest = 0;
                for (double U = 0; U <= L.patchSize; U += 50)
                    Wettest = FMath::Max(Wettest, Ride.climate(L.originX + double(P.patch.x) * L.patchSize + U).spring);
                if (Wettest >= 0.5)
                    continue;
                if (!P.springs.empty())
                    return Fail(FString::Printf(TEXT("dry patch %lld holds a spring"), (long long)P.patch.x));
                for (double V = 25; V < L.patchSize; V += 50)
                    for (double U = 25; U < L.patchSize; U += 50)
                        if (Ride.inPool(L.originX + double(P.patch.x) * L.patchSize + U, L.originY + double(P.patch.y) * L.patchSize + V))
                            return Fail(FString::Printf(TEXT("dry patch %lld has a decorative pool"), (long long)P.patch.x));
            }
            // The tallest point of the tallest dune.
            const warm::Dune* Best = nullptr;
            for (const warm::Dune& D : Ride.dunes())
                if (D.kind != warm::DuneKind::Blowout && (!Best || D.height > Best->height))
                    Best = &D;
            if (!Best)
                return Fail(TEXT("the ride has no dune to climb"));
            const genfield::Field& Def = Field->Definition();
            for (double Dy = -Best->reach(); Dy <= Best->reach(); Dy += 20)
                for (double Dx = -Best->reach(); Dx <= Best->reach(); Dx += 20)
                {
                    const double X = Best->x + Dx, Y = Best->y + Dy;
                    const double Up = genfield::surfaceHeight(Def, X, Y) - genfield::detail::height(Ride.base(), X, Y);
                    if (Up > Lift)
                        Lift = Up, Goal = FVector2D(X, Y);
                }
            if (Lift < 15)
                return Fail(FString::Printf(TEXT("the tallest dune raises this client's ground by only %.0f cm"), Lift));
            Route = {WarmRegionsProbeTrail(L, 150), WarmRegionsProbeTrail(L, Goal.X - L.originX), Goal};
        }
        // The built-in arena's walls stand 50 m from the origin; a 6 x 1 field runs past the east one.
        if (APastureState::UsesBuiltInArena(World->GetMapName()))
            for (const FVector2D& W : Route)
                if (FMath::Abs(W.X) > 4850 || FMath::Abs(W.Y) > 4850)
                    return Fail(FString::Printf(TEXT("role %d's goal (%.0f, %.0f) stands beyond the arena's walls: run the probe on -FieldPatches=4x1"), Role, W.X, W.Y));
    }
    // The harness gives a pair about 90 s; report before it gives up.
    if (Elapsed > 75)
        return Fail(FString::Printf(TEXT("role %d stuck in phase %d with %d waypoints left"), Role, Phase, Route.Num()));
    const FVector At = Self.GetActorLocation();
    auto Next = [&] { ++Phase, PhaseStart = Elapsed; };

    if (Phase == 0 && Role == 0)
    {
        // This client's own collision at each split-rock half: a trace from above must stop on it.
        int32 Hit = 0;
        for (const warm::PatchWarm& P : Warm->Plans())
            for (const biome::Solid& S : P.solids)
            {
                UBoxComponent* Box = Warm->SolidFor(S.id);
                if (!Box)
                    return Fail(FString::Printf(TEXT("split rock half %016llx has no collision here"), (unsigned long long)S.id));
                FHitResult H;
                const FVector Top(S.body.x, S.body.y, S.body.z + S.body.ez + 200);
                if (!World->LineTraceSingleByChannel(H, Top, Top - FVector(0, 0, 400), ECC_Pawn) || H.GetComponent() != Box)
                    return Fail(FString::Printf(TEXT("a trace onto split rock half %016llx hit %s"), (unsigned long long)S.id,
                                                H.GetComponent() ? *H.GetComponent()->GetName() : TEXT("nothing")));
                ++Hit;
            }
        if (Hit != 2)
            return Fail(FString::Printf(TEXT("expected the split rock's two halves, traced %d"), Hit));
        return Next();
    }
    if (Phase == 0)
        return Next();

    if (Phase == 1)
    {
        // Follow the waypoints: gallop on the trail, walk the last stretch.
        if (Route.Num() > 0)
        {
            const FVector2D To = Route[0] - FVector2D(At.X, At.Y);
            const bool bLast = Route.Num() == 1;
            if (Closest <= 0 || To.Size() < Closest - 10)
                Closest = To.Size(), Improved = Elapsed;
            if (Elapsed - Logged > 5)
            {
                Logged = Elapsed;
                UE_LOG(LogTemp, Display, TEXT("WarmRegionsProbe: role %d at (%.0f, %.0f, %.0f), %.0f cm from waypoint (%.0f, %.0f), %d left"), Role, At.X, At.Y, At.Z,
                       To.Size(), Route[0].X, Route[0].Y, Route.Num());
            }
            if (Elapsed - Improved > 10)
            {
                // Name what stands in the way, with this client's own sweep.
                const UCapsuleComponent* Capsule = Self.GetCapsuleComponent();
                FCollisionQueryParams Params(TEXT("WarmRegionsProbeStall"), false, &Self);
                FHitResult H;
                const FVector Ahead = At + FVector(To.X, To.Y, 0).GetSafeNormal() * 150;
                World->SweepSingleByChannel(H, At, Ahead, FQuat::Identity, ECC_Pawn,
                                            FCollisionShape::MakeCapsule(Capsule->GetScaledCapsuleRadius(), Capsule->GetScaledCapsuleHalfHeight()), Params); // lint-ok: capsule-as-body names what blocks the movement capsule
                return Fail(FString::Printf(TEXT("role %d stalled at (%.0f, %.0f, %.0f), %.0f cm from waypoint (%.0f, %.0f) with %d left; ahead: %s of %s at (%.0f, %.0f, %.0f)"),
                                            Role, At.X, At.Y, At.Z, To.Size(), Route[0].X, Route[0].Y, Route.Num(),
                                            H.GetComponent() ? *H.GetComponent()->GetName() : TEXT("nothing"),
                                            H.GetActor() ? *H.GetActor()->GetName() : TEXT("nothing"), H.ImpactPoint.X, H.ImpactPoint.Y, H.ImpactPoint.Z));
            }
            if (To.Size() > (bLast ? 45 : 120))
            {
                Self.RequestGait(bLast || To.Size() < 300 ? EHorseGait::Walk : EHorseGait::Gallop);
                Self.AddMovementInput(FVector(To.X, To.Y, 0).GetSafeNormal());
                return;
            }
            WarmRegionsProbeCapture(Role, *FString::Printf(TEXT("Waypoint%d"), Shots++));
            Route.RemoveAt(0);
            Closest = 0;
            if (Route.Num() > 0)
                return;
        }
        if (Self.GetVelocity().Size2D() > 15)
            return;
        WarmRegionsProbeCapture(Role, TEXT("Goal"));
        return Next();
    }

    // Standing at the goal: the hooves must rest on this client's warm ground.
    const double Foot = At.Z - Self.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    const double Ground = Field->SurfaceZ(At);
    const double Flat = genfield::detail::height(Ride.base(), At.X, At.Y);
    if (Role == 0)
    {
        const warm::Spring& S = Ride.springs().front();
        const double Distance = FVector2D(At.X - S.x, At.Y - S.y).Size();
        const double Rim = Field->SurfaceZ(FVector(S.x + S.hollow + 60, S.y, 0));
        int32 Near = 0;
        for (const warm::PatchWarm& P : Warm->Plans())
            for (const warm::FormItem& F : P.forms)
                Near += FVector2D(F.x - S.x, F.y - S.y).Size() < 300;
        if (Distance > S.pool + 60)
            return Fail(FString::Printf(TEXT("stopped %.0f cm from the spring, outside the pool's edge"), Distance));
        if (Ground > Rim - 10 || FMath::Abs(Foot - Ground) > 25)
            return Fail(FString::Printf(TEXT("not standing in the spring's hollow: hooves at %.0f, ground %.0f, rim %.0f"), Foot, Ground, Rim));
        return Pass(FString::Printf(TEXT("followed the trail past the split rock (both halves solid here) into the spring hollow, %.0f cm below the rim and %.0f cm from the pool's centre, with %d plants within 3 m; plan %016llx matches the server"),
                                    Rim - Ground, Distance, Near, (unsigned long long)Warm->PlanDigest()));
    }
    if (FVector2D(At.X - Goal.X, At.Y - Goal.Y).Size() > 90)
        return Fail(FString::Printf(TEXT("stopped %.0f cm from the dune's crest"), FVector2D(At.X - Goal.X, At.Y - Goal.Y).Size()));
    if (Foot - Flat < 0.5 * Lift || FMath::Abs(Foot - Ground) > 25)
        return Fail(FString::Printf(TEXT("not standing on the dune: hooves %.0f cm above the ground it covers (the crest rises %.0f), %.0f from this client's ground"),
                                    Foot - Flat, Lift, Foot - Ground));
    Pass(FString::Printf(TEXT("no dry patch holds a pool; climbed a dune and stood %.0f cm above the ground it covers on this client's collision; plan %016llx matches the server"),
                         Foot - Flat, (unsigned long long)Warm->PlanDigest()));
}
