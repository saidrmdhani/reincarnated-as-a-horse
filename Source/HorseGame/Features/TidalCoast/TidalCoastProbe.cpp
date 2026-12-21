#include "Features/TidalCoast/TidalCoastProbe.h"

#include "Components/CapsuleComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/TidalCoast/TidalCoastActor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerState.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Pasture.h"
#include "Foundation/HorseBody.h"

namespace
{
AHorseRunner* TidalCoastProbePeer(UWorld* World, const AHorseRunner& Self)
{
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (*It != &Self)
            return *It;
    return nullptr;
}

// test-server.sh stops clients 90 s after launch, about 70 s after they join: report before that.
constexpr float TidalCoastProbeTimeout = 62;

bool TidalCoastProbeLow() { return FParse::Param(FCommandLine::Get(), TEXT("TidalCoastProbeLow")); }

TArray<FVector2D> TidalCoastPath(const coast::Line& Line)
{
    TArray<FVector2D> Out;
    for (const coast::P2& P : Line.p)
        Out.Add(FVector2D(P.x, P.y));
    return Out;
}
} // namespace

bool UTidalCoastProbe::Ready()
{
    const UTidalCoastFeature* Feature = GetWorld()->GetSubsystem<UTidalCoastFeature>();
    const ATidalCoast* Def = ATidalCoast::Find(GetWorld());
    if (!Feature || !Def || !Feature->IsReady() || !Feature->DigestsMatch())
    {
        if (Elapsed > TidalCoastProbeTimeout - 5)
            Fail(FString::Printf(TEXT("the coast never matched the server here (ready %d, ground %016llx vs %016llx, step %d vs %d); enable "
                                      "GenerationField and TidalCoast with -FieldPatches=4x4"),
                                 Feature && Feature->IsReady(), Feature ? Feature->GetGroundDigest() : 0ull, Def ? Def->GetServerGroundDigest() : 0ull,
                                 Feature ? Feature->GetStep() : -1, Def ? Def->GetClock().Step : -1));
        return false;
    }
    const coast::Ground& G = *Feature->GetCoast();
    if (PlannedFor != &G)
    {
        PlannedFor = &G;
        PlannedRim = int32(G.rimWalls().size()), PlannedClosure = int32(G.closureWalls().size());
    }
    // Catches a client that built different walls, or left the closure collision in another state
    // from the tide it shows: a phantom wall at low water, or none at high water.
    if (Def->RimWallCount() != PlannedRim || Def->ClosureWallCount() != PlannedClosure || Def->RimWallCount() == 0)
        return Fail(FString::Printf(TEXT("%d rim and %d closure walls here, the coast plans %d and %d"), Def->RimWallCount(), Def->ClosureWallCount(),
                                    PlannedRim, PlannedClosure)),
               false;
    const int32 Blocking = Def->ClosureWallsBlocking();
    if (Blocking != (Feature->IsClosed() ? Def->ClosureWallCount() : 0))
        return Fail(FString::Printf(TEXT("%d closure walls block here at step %d, but the tide has the shortcut %s"), Blocking, Feature->GetStep(),
                                    Feature->IsClosed() ? TEXT("closed") : TEXT("open"))),
               false;
    if (bChecked)
        return true;
    // Catches a water actor left showing an older step (or step 0 on a late joiner).
    const ATidalCoastWater* Water = Feature->GetWaterActor();
    if (!Water)
        return Fail(TEXT("no water actor on this client")), false;
    const int32 Expected = int32(G.surf(Feature->GetLevel()).size());
    if (Water->ShownStep() != Feature->GetStep() || Water->SurfCount() != Expected || Water->ItemCount() == 0)
        return Fail(FString::Printf(TEXT("the water shows step %d with %d surf marks and %d kit items; the tide is at step %d with %d marks"), Water->ShownStep(),
                                    Water->SurfCount(), Water->ItemCount(), Feature->GetStep(), Expected)),
               false;
    UE_LOG(LogTemp, Display, TEXT("TidalCoastProbe: step %d, level %.1f, shortcut %s (crest depth %.1f), %d surf marks, %d kit items, %d/%d closure walls on"),
           Feature->GetStep(), Feature->GetLevel(), Feature->IsClosed() ? TEXT("closed") : TEXT("open"), G.crestDepth(Feature->GetLevel()), Expected,
           Water->ItemCount(), Blocking, Def->ClosureWallCount());
    bChecked = true;
    return true;
}

bool UTidalCoastProbe::Follow(AHorseRunner& Self, const TArray<FVector2D>& Path, int32& Index, float Reach)
{
    const FVector2D At(Self.GetActorLocation());
    while (Index < Path.Num() - 1 && FVector2D::Distance(At, Path[Index]) < Reach)
        ++Index;
    if (Index >= Path.Num())
        return true;
    if (Index == Path.Num() - 1 && FVector2D::Distance(At, Path[Index]) < Reach)
        return true;
    Self.AddMovementInput(FVector(Path[Index] - At, 0).GetSafeNormal());
    return false;
}

void UTidalCoastProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    if (!Ready())
        return;
    const UTidalCoastFeature* Feature = GetWorld()->GetSubsystem<UTidalCoastFeature>();
    const coast::Ground& G = *Feature->GetCoast();
    const FVector At = Peer.GetActorLocation();
    const coast::P2 Crest = G.crest(), Landing = G.landing();
    const double ToCrest = FVector2D::Distance(FVector2D(At), FVector2D(Crest.x, Crest.y));
    const int32 Side = G.crestSide(At.X, At.Y);
    if (TidalCoastProbeLow())
    {
        bSawCrossed |= Side < 0 && ToCrest < 500;
        bSawLanding |= bSawCrossed && FVector2D::Distance(FVector2D(At), FVector2D(Landing.x, Landing.y)) < 220;
        return;
    }
    // Remote horses are interpolated: 40 cm of allowance, and this copy only ever fails.
    if (Feature->IsClosed() && Side < 0 && ToCrest < 300)
        return Fail(FString::Printf(TEXT("this client saw the other horse %.0f cm from the crest on the inlet's side while the shortcut was closed"), ToCrest));
    const bool bHeldNow = Side > 0 && ToCrest < 450 && Peer.GetVelocity().Size2D() < 60 && Feature->IsClosed();
    WatchHeld = bHeldNow ? WatchHeld + DeltaTime : 0;
    bSawHeld |= WatchHeld > 1.0f;
    bSawLanding |= bSawHeld && FVector2D::Distance(FVector2D(At), FVector2D(Landing.x, Landing.y)) < 220;
}

void UTidalCoastProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    if (!Ready())
        return;
    const UTidalCoastFeature* Feature = GetWorld()->GetSubsystem<UTidalCoastFeature>();
    const ATidalCoast* Def = ATidalCoast::Find(GetWorld());
    const coast::Ground& G = *Feature->GetCoast();
    const bool bLow = TidalCoastProbeLow();
    if (FParse::Param(FCommandLine::Get(), TEXT("TidalCoastProbeLate")))
    {
        // A late joiner rebuilt the server's current tide from the replicated clock alone.
        if (Feature->GetStep() <= 0)
            return Elapsed > 60 ? Fail(TEXT("the server's clock never moved past step 0; run the session with -TidalCoastRate")) : void();
        return Pass(FString::Printf(TEXT("late joiner rebuilt step %d (level %.1f, shortcut %s, tide %016llx) with %d of %d closure walls on; ground %016llx "
                                         "matches the server"),
                                    Feature->GetStep(), Feature->GetLevel(), Feature->IsClosed() ? TEXT("closed") : TEXT("open"), Feature->GetTideDigest(),
                                    Def->ClosureWallsBlocking(), Def->ClosureWallCount(), Feature->GetGroundDigest()));
    }
    const AHorseRunner* Peer = TidalCoastProbePeer(GetWorld(), Self);
    const APlayerState* Mine = Self.GetPlayerState();
    const APlayerState* Theirs = Peer ? Peer->GetPlayerState() : nullptr;
    if (!Peer || !Mine || !Theirs)
        return;
    if (Mine->GetPlayerId() > Theirs->GetPlayerId())
    {
        // The second rider watches the first.
        const auto* Watcher = Peer->FindComponentByClass<UTidalCoastProbe>();
        if (bLow && Watcher && Watcher->SawCrossed() && Watcher->SawLanding())
            Pass(FString::Printf(TEXT("coast and tide match the server at step %d; watched the other rider cross the open shortcut to the landing"),
                                 Feature->GetStep()));
        else if (!bLow && Watcher && Watcher->SawHeld() && Watcher->SawLanding())
            Pass(FString::Printf(TEXT("coast and tide match the server at step %d; watched the other rider held at the closed shortcut, then at the landing"),
                                 Feature->GetStep()));
        else if (Elapsed > TidalCoastProbeTimeout)
            Fail(FString::Printf(TEXT("watched: held %d, crossed %d, landing %d"), Watcher && Watcher->SawHeld(), Watcher && Watcher->SawCrossed(),
                                 Watcher && Watcher->SawLanding()));
        return;
    }
    const AGenerationField* Field = AGenerationField::Find(GetWorld());
    if (!Field)
        return Fail(TEXT("no generation field"));
    const FVector At = Self.GetActorLocation();
    const bool bFalling = Self.GetCharacterMovement()->IsFalling();
    // Catches a client without the field's collision: the horse walks on the arena floor under the ground.
    const genfield::Layout& L = Field->Definition().layout;
    const bool bOnField = At.X > L.originX + 100 && At.X < L.originX + L.patchesX * L.patchSize - 100 && At.Y > L.originY + 100 &&
                          At.Y < L.originY + L.patchesY * L.patchSize - 100;
    const double Feet = At.Z - Self.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    const double Sunk = Field->SurfaceZ(At) - Feet;
    if (bOnField && !bFalling && Sunk > 25)
        return Fail(FString::Printf(TEXT("the horse's feet are %.0f cm under the built ground at %s: this client lacks the field's collision"), Sunk,
                                    *At.ToCompactString()));
    const coast::P2 Crest = G.crest(), Landing = G.landing(), Entry = G.entry();
    const double ToCrest = FVector2D::Distance(FVector2D(At), FVector2D(Crest.x, Crest.y));
    const int32 Side = G.crestSide(At.X, At.Y);
    const TArray<FVector2D> High = TidalCoastPath(G.highRoute()), Low = TidalCoastPath(G.lowRoute());
    if (!bLow && Feature->IsClosed() && Side < 0 && ToCrest < 300)
        return Fail(FString::Printf(TEXT("the horse got %.0f cm past the closed shortcut's crest: the walls did not hold it"), ToCrest));
    if (Leg == 0)
    {
        // In over the landward rim, the gentle way up from the arena, to the high route's start.
        Self.RequestGait(EHorseGait::Gallop);
        const TArray<FVector2D> In = {FVector2D(Entry.x, Entry.y), High[0]};
        if (Follow(Self, In, Waypoint, 120))
            Leg = 1, Waypoint = 0;
    }
    else if (Leg == 1)
    {
        // Down the beach to the shortcut's start.
        Self.RequestGait(EHorseGait::Canter);
        const TArray<FVector2D> Down = {High[0], Low[0]};
        if (Follow(Self, Down, Waypoint, 100))
            Leg = 2, Waypoint = 0;
    }
    else if (Leg == 2)
    {
        // Along the low route towards the crest (and, when it is open, on to the landing).
        Self.RequestGait(ToCrest < 700 ? EHorseGait::Trot : EHorseGait::Canter);
        if (bLow)
        {
            const stream::Water W = Feature->WaterAt(At);
            if (ToCrest < 120 && W.wet && W.depth > coast::kWadeLimit + 5)
                return Fail(FString::Printf(TEXT("the open shortcut's crest is %.0f cm deep"), W.depth));
            if (Follow(Self, Low, Waypoint, 110))
                return Pass(FString::Printf(TEXT("rode the open shortcut over its crest to the landing at step %d (level %.1f, crest depth %.1f), no wall "
                                                 "in the way"),
                                            Feature->GetStep(), Feature->GetLevel(), G.crestDepth(Feature->GetLevel())));
        }
        else
        {
            Follow(Self, Low, Waypoint, 110);
            StillSeconds = Self.GetVelocity().Size2D() < 40 && ToCrest < 450 && Side > 0 ? StillSeconds + DeltaTime : 0;
            // Two seconds, so the watcher's interpolated copy (which needs one) sees it held too.
            if (StillSeconds > 2.0f)
            {
                // Server corrections could hold a client that lacks the walls, so this client must find them.
                const FVector Ahead = Self.GetActorForwardVector().GetSafeNormal2D();
                FCollisionQueryParams Query(TEXT("TidalCoastProbe"), true, &Self);
                FHitResult Hit;
                const FVector ChestExtent(horse::headOnReach(), horse::kBody[0].ey, horse::kBody[0].ez);
                const FVector Chest = At + FVector(0, 0, 46);
                const bool bHit = GetWorld()->SweepSingleByChannel(Hit, Chest, Chest + Ahead * 30, FQuat(FRotator(0, Ahead.Rotation().Yaw, 0)), ECC_Pawn,
                                                                  FCollisionShape::MakeBox(ChestExtent), Query);
                if (!bHit || Hit.GetActor() != Def || !Def->IsClosureWall(Hit.GetComponent()))
                    return Fail(FString::Printf(TEXT("held %.0f cm from the crest, but this client's sweep ahead hit %s"), ToCrest,
                                                bHit && Hit.GetComponent() ? *Hit.GetComponent()->GetName() : TEXT("nothing")));
                UE_LOG(LogTemp, Display, TEXT("TidalCoastProbe: held %.0f cm from the closed crest (depth %.1f) by %s"), ToCrest,
                       G.crestDepth(Feature->GetLevel()), *Hit.GetComponent()->GetName());
                Note = Hit.GetComponent()->GetName();
                bHeld = true;
                Leg = 3, Waypoint = 0;
            }
        }
    }
    else if (Leg == 3)
    {
        // Turn round at the walls (the coast leaves room, tested offline) and retrace the low route to
        // the beach, then up to the high route.
        Self.RequestGait(ToCrest < 700 ? EHorseGait::Trot : EHorseGait::Canter);
        const TArray<FVector2D> Back = {Low[2], Low[1], Low[0], High[0]};
        if (Follow(Self, Back, Waypoint, 110))
            Leg = 4, Waypoint = 0;
    }
    else
    {
        // Over the headland and down the ramp to the landing, dry all the way.
        Self.RequestGait(EHorseGait::Canter);
        const stream::Water W = Feature->WaterAt(At);
        if (W.wet && !bFalling)
            return Fail(FString::Printf(TEXT("the high route is under %.0f cm of water at %s"), W.depth, *At.ToCompactString()));
        if (Follow(Self, High, Waypoint, 110))
        {
            const double ToLanding = FVector2D::Distance(FVector2D(At), FVector2D(Landing.x, Landing.y));
            return Pass(FString::Printf(TEXT("held at the closed shortcut by %s, then rode the dry high route to the landing (%.0f cm away) at step %d, "
                                             "level %.1f, crest depth %.1f"),
                                        *Note, ToLanding, Feature->GetStep(), Feature->GetLevel(), G.crestDepth(Feature->GetLevel())));
        }
    }
    if (FMath::FloorToInt(Elapsed / 5) != FMath::FloorToInt((Elapsed - DeltaTime) / 5))
        UE_LOG(LogTemp, Display, TEXT("TidalCoastProbe: leg %d waypoint %d at %s (coast a %.0f q %.0f), %.0f cm from the crest, side %d, feet %.1f over %.1f, %.0f s"),
               Leg, Waypoint, *At.ToCompactString(), G.canonA(At.X, At.Y), G.canonQ(At.X, At.Y), ToCrest, Side, Feet, Field->SurfaceZ(At), Elapsed);
    if (Elapsed > TidalCoastProbeTimeout)
        Fail(FString::Printf(TEXT("leg %d waypoint %d at %s after %.0f s%s"), Leg, Waypoint, *At.ToCompactString(), Elapsed,
                             bHeld ? TEXT(", was held at the crest") : TEXT("")));
}
