#include "Features/Upheaval/UpheavalProbe.h"

#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/Upheaval/UpheavalActor.h"
#include "Features/Watercourse/WatercourseActor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerState.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Pasture.h"

namespace
{
// test-server.sh stops clients 90 s after launch, about 70 s after they join: report before that.
constexpr float UpheavalProbeTimeout = 55;

AHorseRunner* UpheavalProbePeer(UWorld* World, const AHorseRunner& Self)
{
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (*It != &Self)
            return *It;
    return nullptr;
}

double UpheavalProbeFeet(const AHorseRunner& Horse)
{
    return Horse.GetActorLocation().Z - Horse.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
}

FVector2D UpheavalProbeP(const upheaval::P2& P) { return FVector2D(P.x, P.y); }

// The probe's checks follow the drill only when the server is running it.
bool UpheavalProbeIsDrill(const UUpheavalFeature& Feature, const genfield::Layout& Layout)
{
    const upheaval::Log Drill{upheaval::drill(Layout, 40)};
    return upheaval::digest(Feature.GetLog()) == upheaval::digest(Drill);
}
} // namespace

bool UUpheavalProbe::Ready()
{
    const UUpheavalFeature* Feature = GetWorld()->GetSubsystem<UUpheavalFeature>();
    if (!Feature || !Feature->IsReady() || !Feature->DigestsMatch() || !AGenerationField::Find(GetWorld()))
    {
        if (Elapsed > UpheavalProbeTimeout - 5)
            Fail(FString::Printf(TEXT("the upheaval never matched the server here (ready %d, %d events applied, field %016llx, log %d events); enable "
                                      "GenerationField and Upheaval on every peer"),
                                 Feature && Feature->IsReady(), Feature ? Feature->GetApplied() : -1, Feature ? Feature->GetFieldChecksum() : 0ull,
                                 Feature ? int32(Feature->GetLog().events.size()) : -1));
        return false;
    }
    return true;
}

// This client's own collision under (X, Y), ignoring horses and the solid props: it must be the field's,
// at the height this client's upheaval terrain gives. Catches a client whose collision lags its terrain
// or the server's (the horse would stand on ground nobody sees).
bool UUpheavalProbe::CheckGroundTrace(double X, double Y, const TCHAR* What, FString& Note)
{
    const UUpheavalFeature* Feature = GetWorld()->GetSubsystem<UUpheavalFeature>();
    const AGenerationField* Field = AGenerationField::Find(GetWorld());
    const upheaval::Terrain* Terrain = Feature->GetTerrain();
    const double Expected = Terrain->surface(X, Y);
    FCollisionQueryParams Query(TEXT("UpheavalProbeGround"), true);
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        Query.AddIgnoredActor(*It);
    if (AUpheavalLog* Log = AUpheavalLog::Find(GetWorld()))
        Query.AddIgnoredActor(Log);
    FHitResult Hit;
    const bool bHit = GetWorld()->LineTraceSingleByChannel(Hit, FVector(X, Y, Expected + 1500), FVector(X, Y, Expected - 1500), ECC_Pawn, Query);
    if (!bHit || Hit.GetActor() != Field)
    {
        Fail(FString::Printf(TEXT("this client's trace at the %s (%.0f, %.0f) hit %s, not the field"), What, X, Y,
                             bHit && Hit.GetComponent() ? *Hit.GetComponent()->GetPathName() : TEXT("nothing")));
        return false;
    }
    if (FMath::Abs(Hit.ImpactPoint.Z - Expected) > 10)
    {
        Fail(FString::Printf(TEXT("this client's trace at the %s hit the field at %.1f, its upheaval terrain says %.1f"), What, Hit.ImpactPoint.Z, Expected));
        return false;
    }
    Note += FString::Printf(TEXT("; trace at the %s %.1f vs %.1f"), What, Hit.ImpactPoint.Z, Expected);
    return true;
}

void UUpheavalProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    const UUpheavalRescue* Rescue = Peer.FindComponentByClass<UUpheavalRescue>();
    if (!Rescue || Rescue->GetRescues() == 0)
        return;
    // Remote horses are interpolated: a rescued peer must settle within 2 m of the refuge it was given.
    const bool bThere = FVector2D::Distance(FVector2D(Peer.GetActorLocation()), FVector2D(Rescue->GetLastRefuge())) < 200;
    SeenSeconds = bThere ? SeenSeconds + DeltaTime : 0;
    bSawRescued |= SeenSeconds > 1.0f;
}

bool UUpheavalProbe::DriveLate()
{
    const UUpheavalFeature* Feature = GetWorld()->GetSubsystem<UUpheavalFeature>();
    const upheaval::Terrain* Terrain = Feature->GetTerrain();
    const int32 Total = int32(Feature->GetLog().events.size());
    if (Total == 0 || Feature->GetApplied() < Total)
    {
        if (Elapsed > UpheavalProbeTimeout)
            Fail(FString::Printf(TEXT("a late joiner should find every event landed: %d of %d applied at step %d"), Feature->GetApplied(), Total,
                                 Feature->GetStep()));
        return true;
    }
    // Catches a cold join that replays the explosions: deposits only.
    if (Feature->GetWitnessedBursts() != 0 || Feature->GetWitnessedEvents() != 0)
        return Fail(FString::Printf(TEXT("a late joiner replayed %d active effects of %d events it never saw land"), Feature->GetWitnessedBursts(),
                                    Feature->GetWitnessedEvents())),
               true;
    FString Note;
    const UWatercourseFeature* Water = Feature->GetWatercourse();
    if (Water && Terrain->network())
    {
        const upheaval::Imprint* Island = nullptr;
        const upheaval::Imprint* Dammed = nullptr;
        for (const upheaval::Imprint& M : Terrain->imprints())
        {
            Island = !Island && M.island ? &M : Island;
            Dammed = !Dammed && M.dam.found ? &M : Dammed;
        }
        if (!Island || !Dammed)
            return Fail(FString::Printf(TEXT("the showcase over the watercourse should leave a new island and a dammed reach (island %d, dam %d)"),
                                        Island != nullptr, Dammed != nullptr)),
                   true;
        // Its crater may hold water; its rim must stand clear of the lake.
        const double RimX = Island->cx + Island->crater * 1.1, RimY = Island->cy;
        const double Top = Terrain->surface(RimX, RimY);
        if (Top < Island->water + 15 || Terrain->wetAt(RimX, RimY))
            return Fail(FString::Printf(TEXT("the island's rim stands at %.0f, the lake at %.0f: it is not above the water"), Top, Island->water)), true;
        const int32 Reach = Dammed->dam.reach;
        const course::Flow& Flow = Water->GetFlow();
        const course::Reach& R = Terrain->network()->reaches()[size_t(Reach)];
        int32 Wet = 0;
        for (size_t K = Dammed->dam.dry0; K <= Dammed->dam.dry1 && K < R.bed.size(); ++K)
            Wet += Flow.level[size_t(Reach)][K] > R.bed[K] + 1e-6;
        // Catches a dam that only exists in the land: the watercourse must stop carrying water past it.
        if (Wet || Terrain->reachState(Reach) == 0)
            return Fail(FString::Printf(TEXT("reach %d is dammed, but the watercourse still carries water on %d nodes below the dam (state %d)"), Reach, Wet,
                                        Terrain->reachState(Reach))),
                   true;
        Note = FString::Printf(TEXT("; island rim %.0f over the lake's %.0f; reach %d %s, dry from node %d to %d"), Top, Island->water, Reach,
                               Terrain->reachState(Reach) == 2 ? TEXT("redirected") : TEXT("closed"), int32(Dammed->dam.dry0), int32(Dammed->dam.dry1));
        if (!CheckGroundTrace(RimX, RimY, TEXT("island's rim"), Note))
            return true;
    }
    else if (!Terrain->imprints().empty() && !CheckGroundTrace(Terrain->imprints()[0].cx, Terrain->imprints()[0].cy, TEXT("first event"), Note))
        return true;
    Pass(FString::Printf(TEXT("late joiner rebuilt all %d events at step %d with no active effect replayed; field %016llx matches the server%s"), Total,
                         Feature->GetStep(), Feature->GetFieldChecksum(), *Note));
    return true;
}

bool UUpheavalProbe::DriveScript()
{
    // Another script (the showcase in the session): every peer builds what the server built, and saw
    // something land.
    const UUpheavalFeature* Feature = GetWorld()->GetSubsystem<UUpheavalFeature>();
    const int32 Total = int32(Feature->GetLog().events.size());
    if (Total == 0 || Feature->GetApplied() < Total || Feature->GetWitnessedBursts() == 0)
    {
        if (Elapsed > UpheavalProbeTimeout)
            Fail(FString::Printf(TEXT("%d of %d events applied at step %d and %d active effects seen; run with -UpheavalRate=0.25"), Feature->GetApplied(),
                                 Total, Feature->GetStep(), Feature->GetWitnessedBursts()));
        return true;
    }
    FString Note;
    for (const upheaval::Imprint& M : Feature->GetTerrain()->imprints())
        if (!Feature->GetTerrain()->wetAt(M.cx, M.cy) && !CheckGroundTrace(M.cx, M.cy, *FString::Printf(TEXT("event %d"), M.index), Note))
            return true;
    Pass(FString::Printf(TEXT("all %d events applied at step %d, %d active effects seen, field %016llx matches the server%s"), Total, Feature->GetStep(),
                         Feature->GetWitnessedBursts(), Feature->GetFieldChecksum(), *Note));
    return true;
}

void UUpheavalProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    if (!Ready())
        return;
    if (FParse::Param(FCommandLine::Get(), TEXT("UpheavalProbeLate")))
    {
        DriveLate();
        return;
    }
    UUpheavalFeature* Feature = GetWorld()->GetSubsystem<UUpheavalFeature>();
    const AGenerationField* Field = AGenerationField::Find(GetWorld());
    const genfield::Layout& L = Field->Definition().layout;
    if (!UpheavalProbeIsDrill(*Feature, L))
    {
        DriveScript();
        return;
    }
    const AHorseRunner* Peer = UpheavalProbePeer(GetWorld(), Self);
    const APlayerState* Mine = Self.GetPlayerState();
    const APlayerState* Theirs = Peer ? Peer->GetPlayerState() : nullptr;
    UUpheavalRescue* Rescue = Self.FindComponentByClass<UUpheavalRescue>();
    if (!Peer || !Mine || !Theirs || !Rescue)
        return;
    const upheaval::Terrain* Terrain = Feature->GetTerrain();
    const FVector At = Self.GetActorLocation();
    const bool bFalling = Self.GetCharacterMovement()->IsFalling();
    const bool bFirst = Mine->GetPlayerId() < Theirs->GetPlayerId();
    const FVector2D Stand = UpheavalProbeP(upheaval::standPoint(L)), WatchAt = UpheavalProbeP(upheaval::watchPoint(L));
    const FVector2D Target = bFirst ? Stand : WatchAt;
    const double Feet = UpheavalProbeFeet(Self);
    const double Sunk = Field->SurfaceZ(At) - Feet;
    // Catches a client without the field's collision. The first rider's rescue may arrive a moment after
    // its field rebuilt over it; the rescue checks cover that stretch.
    const bool bRescuePending = bFirst && Rescue->GetLastEvent() < 0 && Feature->GetApplied() >= 1;
    if (Feature->GetTravel().inside(At.X, At.Y) && !bFalling && Sunk > 30 && !bRescuePending && Leg < 2)
        return Fail(FString::Printf(TEXT("the horse's feet are %.0f cm under the built ground at %s"), Sunk, *At.ToCompactString()));
    if (Leg == 0)
    {
        Self.RequestGait(EHorseGait::Trot);
        Self.AddMovementInput(FVector(Target - FVector2D(At), 0).GetSafeNormal());
        if (FVector2D::Distance(FVector2D(At), Target) < 60)
            Leg = 1;
    }
    else if (Leg == 1)
    {
        Self.RequestGait(EHorseGait::Walk);
        if (FVector2D::Distance(FVector2D(At), Target) > 60)
            Self.AddMovementInput(FVector(Target - FVector2D(At), 0).GetSafeNormal());
    }
    if (bFirst)
    {
        // The first rider waits on the stand point under the cue until the slide lands and the server
        // takes it to a refuge.
        if (Leg == 1 && Feature->CueShowing(0))
            bSawCue = true;
        bWasThere |= Leg == 1 && Feature->GetApplied() == 0 && FVector2D::Distance(FVector2D(At), Stand) < 80;
        if (Rescue->GetLastEvent() < 0)
        {
            if (Feature->GetApplied() >= 1 && Feature->GetStep() > Feature->GetLog().events[0].step + 6)
                return Fail(FString::Printf(TEXT("the slide landed %d steps ago %s, but the server never took this horse to a refuge (at %s, %.0f cm from the "
                                                 "stand point)"),
                                            Feature->GetStep() - Feature->GetLog().events[0].step, bWasThere ? TEXT("on it") : TEXT("before it arrived"),
                                            *At.ToCompactString(), FVector2D::Distance(FVector2D(At), Stand)));
            if (Elapsed > UpheavalProbeTimeout)
                Fail(FString::Printf(TEXT("still waiting at %s on leg %d, step %d, %d events applied"), *At.ToCompactString(), Leg, Feature->GetStep(),
                                     Feature->GetApplied()));
            return;
        }
        Leg = 2;
        const FVector Refuge = Rescue->GetLastRefuge();
        const double FromRefuge = FVector2D::Distance(FVector2D(At), FVector2D(Refuge));
        const bool bSettled = !bFalling && FromRefuge < 150 && FMath::Abs(Feet - Field->SurfaceZ(At)) < 30;
        SettleSeconds = bSettled ? SettleSeconds + DeltaTime : 0;
        if (SettleSeconds < 1.0f)
        {
            if (Elapsed > UpheavalProbeTimeout)
                Fail(FString::Printf(TEXT("rescued to %s but never settled there: at %s, feet %.1f over the surface %.1f, falling %d"), *Refuge.ToCompactString(),
                                     *At.ToCompactString(), Feet, Field->SurfaceZ(At), bFalling));
            return;
        }
        if (!bSawCue)
            return Fail(TEXT("rescued, but this client never showed the slide's approach cue while the horse waited under it"));
        if (Feature->GetWitnessedBursts() < 1)
            return Fail(TEXT("this client was here when the slide landed but saw no active effect"));
        // Off the field counts as reachable, so a refuge that fell back to the arena floor must fail here.
        if (!Feature->GetTravel().inside(At.X, At.Y) || !Feature->GetTravel().reachable(At.X, At.Y))
            return Fail(FString::Printf(TEXT("the refuge %s is off the field or somewhere the horse cannot ride out of"), *At.ToCompactString()));
        const double Debris = Terrain->height(Stand.X, Stand.Y) - Terrain->heightUpTo(Stand.X, Stand.Y, 0);
        if (Debris < 30)
            return Fail(FString::Printf(TEXT("rescued, but the slide left only %.0f cm of debris on the stand point"), Debris));
        FString Note = FString::Printf(TEXT("cue seen, %d active effects, rescued from event %d to %s, %.0f cm from the refuge, feet %.1f over %.1f"),
                                       Feature->GetWitnessedBursts(), Rescue->GetLastEvent(), *Refuge.ToCompactString(), FromRefuge, Feet, Field->SurfaceZ(At));
        if (!CheckGroundTrace(Stand.X, Stand.Y, TEXT("stand point"), Note))
            return;
        return Pass(FString::Printf(TEXT("%s; the stand point is under %.0f cm of debris; field %016llx and props %016llx match the server"), *Note, Debris,
                                    Feature->GetFieldChecksum(), Feature->GetPropDigest()));
    }
    // The second rider watches from a safe point: it must see the first rescued, then be refused.
    const UUpheavalProbe* Watcher = Peer->FindComponentByClass<UUpheavalProbe>();
    if (Leg == 1 && !bAsked && Watcher && Watcher->SawRescued() && Self.GetVelocity().Size2D() < 30)
    {
        bAsked = true;
        AskedAt = Elapsed;
        AskedFrom = At;
        RefusalsBefore = Rescue->GetRefusals();
        Rescue->ServerRequestRescue();
    }
    if (!bAsked)
    {
        if (Elapsed > UpheavalProbeTimeout)
            Fail(FString::Printf(TEXT("on leg %d at %s, never saw the other rider settle at its refuge (step %d, %d events applied)"), Leg, *At.ToCompactString(),
                                 Feature->GetStep(), Feature->GetApplied()));
        return;
    }
    const double Moved = FVector2D::Distance(FVector2D(At), FVector2D(AskedFrom));
    // Catches a server that teleports anyone who asks.
    if (Moved > 100)
        return Fail(FString::Printf(TEXT("asked for a rescue on safe ground at %s and was moved %.0f cm"), *AskedFrom.ToCompactString(), Moved));
    if (Rescue->GetRefusals() > RefusalsBefore)
    {
        if (!Rescue->GetLastRefusal().Contains(TEXT("ride out")))
            return Fail(FString::Printf(TEXT("the server refused the rescue for the wrong reason: %s"), *Rescue->GetLastRefusal()));
        FString Note = FString::Printf(TEXT("watched the other rider rescued, then asked on safe ground and was refused (\"%s\"), moved %.0f cm"),
                                       *Rescue->GetLastRefusal(), Moved);
        if (!CheckGroundTrace(Stand.X, Stand.Y, TEXT("stand point"), Note))
            return;
        return Pass(FString::Printf(TEXT("%s; field %016llx with %d events matches the server"), *Note, Feature->GetFieldChecksum(), Feature->GetApplied()));
    }
    if (Elapsed - AskedAt > 5)
        Fail(TEXT("asked for a rescue on safe ground and heard nothing back in 5 s"));
}
