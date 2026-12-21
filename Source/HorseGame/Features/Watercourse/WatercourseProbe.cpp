#include "Features/Watercourse/WatercourseProbe.h"

#include "Components/CapsuleComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/Watercourse/WatercourseActor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerState.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Pasture.h"
#include "Foundation/HorseBody.h"

namespace
{
AHorseRunner* WatercourseProbePeer(UWorld* World, const AHorseRunner& Self)
{
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (*It != &Self)
            return *It;
    return nullptr;
}

// test-server.sh stops clients 90 s after launch, about 70 s after they join: report before that.
constexpr float WatercourseProbeTimeout = 55;

// The marsh's spine and the unit normal from it towards the side a rider comes from.
struct FWatercourseMarsh
{
    FVector2D Mid, Normal, Spine0, Spine1;
    double Soft = 0, Crest = 0, Rim = 0;
};

FWatercourseMarsh WatercourseMarshFor(const course::Ground& G, const FVector& From)
{
    FWatercourseMarsh M;
    const course::Wetland& W = G.wetland();
    const course::Pool& P = G.pools()[size_t(W.pool)];
    M.Spine0 = FVector2D(P.spine.p.front().x, P.spine.p.front().y);
    M.Spine1 = FVector2D(P.spine.p.back().x, P.spine.p.back().y);
    M.Mid = (M.Spine0 + M.Spine1) / 2;
    const FVector2D Along = (M.Spine1 - M.Spine0).GetSafeNormal();
    M.Normal = FVector2D(-Along.Y, Along.X);
    if (FVector2D::DotProduct(FVector2D(From) - M.Mid, M.Normal) < 0)
        M.Normal = -M.Normal;
    M.Soft = W.soft, M.Crest = W.crest, M.Rim = W.rim;
    return M;
}

double WatercourseSpineDistance(const course::Ground& G, const FVector& At)
{
    const course::Pool& P = G.pools()[size_t(G.wetland().pool)];
    return course::detail::nearest(P.spine, At.X, At.Y).distance;
}
} // namespace

bool UWatercourseProbe::Ready()
{
    const UWatercourseFeature* Feature = GetWorld()->GetSubsystem<UWatercourseFeature>();
    const AWatercourse* Def = AWatercourse::Find(GetWorld());
    if (!Feature || !Def || !Feature->IsReady() || !Feature->DigestsMatch())
    {
        if (Elapsed > WatercourseProbeTimeout - 5)
            Fail(FString::Printf(TEXT("the watercourse never matched the server here (ready %d, ground %016llx vs %016llx, step %d vs %d); enable "
                                      "GenerationField and Watercourse with -FieldPatches=4x4"),
                                 Feature && Feature->IsReady(), Feature ? Feature->GetGroundDigest() : 0ull,
                                 Def ? Def->GetServerGroundDigest() : 0ull, Feature ? Feature->GetStep() : -1, Def ? Def->GetClock().Step : -1));
        return false;
    }
    if (Def->WallCount() != int32(Feature->GetNetwork()->blockers().size()) || Def->WallCount() == 0)
    {
        Fail(FString::Printf(TEXT("%d bog walls here, the network plans %d"), Def->WallCount(), int32(Feature->GetNetwork()->blockers().size())));
        return false;
    }
    return CheckFlow();
}

// What this client draws and plays follows the replicated water state: nothing in a dry season.
bool UWatercourseProbe::CheckFlow()
{
    if (bFlowChecked)
        return true;
    const UWatercourseFeature* Feature = GetWorld()->GetSubsystem<UWatercourseFeature>();
    const AWatercourseWater* Water = Feature->GetWaterActor();
    if (!Water)
        return Fail(TEXT("no water actor on this client")), false;
    const course::Ground& G = *Feature->GetNetwork();
    int32 WetReaches = 0;
    for (double Fill : Feature->GetFlow().fill)
        WetReaches += Fill > 0;
    // Catches a water actor left showing an older step (or the wet initial state on a late joiner): its
    // effects must be the current flow's. Headless clients draw nothing, so what is drawn and heard is
    // checked offline (Tools/Watercourse: effectsFollowFlow); voices here are only reported.
    const int32 Expected = int32(G.effects(Feature->GetFlow()).size());
    if (Water->EffectCount() != Expected)
        return Fail(FString::Printf(TEXT("the water shows %d effects, the state at step %d has %d"), Water->EffectCount(), Feature->GetStep(), Expected)), false;
    UE_LOG(LogTemp, Display, TEXT("WatercourseProbe: step %d, %d wet reaches, %d effects, %d voices"), Feature->GetStep(), WetReaches,
           Water->EffectCount(), Water->VoiceCount());
    bFlowChecked = true;
    return true;
}

void UWatercourseProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    if (!Ready())
        return;
    const UWatercourseFeature* Feature = GetWorld()->GetSubsystem<UWatercourseFeature>();
    const course::Ground& G = *Feature->GetNetwork();
    const double D = WatercourseSpineDistance(G, Peer.GetActorLocation());
    // Remote horses are interpolated: a 10 cm allowance, and this copy only ever fails.
    if (D < G.wetland().soft - 10)
        return Fail(FString::Printf(TEXT("this client saw the other horse %.0f cm inside the bog's soft edge"), G.wetland().soft - D));
    // Held: on the firm edge, facing the bog and not moving.
    const FWatercourseMarsh M = WatercourseMarshFor(G, Peer.GetActorLocation());
    const FVector2D Facing = FVector2D(Peer.GetActorForwardVector()).GetSafeNormal();
    const bool bHeld = D < M.Rim + 40 && D > M.Soft - 10 && FVector2D::DotProduct(Facing, -M.Normal) > 0.7 &&
                       Peer.GetVelocity().Size2D() < 60 && Feature->FootingAt(Peer.GetActorLocation()) == course::Footing::Firm;
    WatchHeld = bHeld ? WatchHeld + DeltaTime : 0;
    bSawHeld |= WatchHeld > 1.0f;
}

void UWatercourseProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    if (!Ready())
        return;
    const UWatercourseFeature* Feature = GetWorld()->GetSubsystem<UWatercourseFeature>();
    const AWatercourse* Def = AWatercourse::Find(GetWorld());
    const course::Ground& G = *Feature->GetNetwork();
    if (FParse::Param(FCommandLine::Get(), TEXT("WatercourseProbeLate")))
    {
        // A late joiner rebuilt the server's current step from the replicated clock alone.
        if (Feature->GetStep() <= 0)
            return Elapsed > 60 ? Fail(TEXT("the server's clock never moved past step 0; run the session with -WatercourseRate")) : void();
        return Pass(FString::Printf(TEXT("late joiner rebuilt step %d (state %016llx) and %d bog walls; ground %016llx matches the server"),
                                    Feature->GetStep(), Feature->GetStateDigest(), Def->WallCount(), Feature->GetGroundDigest()));
    }
    const AHorseRunner* Peer = WatercourseProbePeer(GetWorld(), Self);
    const APlayerState* Mine = Self.GetPlayerState();
    const APlayerState* Theirs = Peer ? Peer->GetPlayerState() : nullptr;
    if (!Peer || !Mine || !Theirs)
        return;
    if (Mine->GetPlayerId() > Theirs->GetPlayerId())
    {
        // The second rider watches the first: never in the bog, and held at its edge.
        const auto* Watcher = Peer->FindComponentByClass<UWatercourseProbe>();
        if (Watcher && Watcher->SawHeld())
            Pass(FString::Printf(TEXT("ground and water state match the server at step %d; watched the other rider held at the bog's edge"),
                                 Feature->GetStep()));
        else if (Elapsed > WatercourseProbeTimeout)
            Fail(TEXT("never saw the other rider held at the bog's edge"));
        return;
    }
    const FWatercourseMarsh M = WatercourseMarshFor(G, Self.GetActorLocation());
    const FVector At = Self.GetActorLocation();
    const double D = WatercourseSpineDistance(G, At);
    if (D < M.Soft - 5)
        return Fail(FString::Printf(TEXT("the horse went %.0f cm into the bog: the walls did not refuse it"), M.Soft - D));
    // Outside the marsh on the floodplain, then the crest of the firm edge, then into the bog.
    const FVector2D Outside = M.Mid + M.Normal * (M.Rim + 400), Crest = M.Mid + M.Normal * M.Crest;
    const AGenerationField* Field = AGenerationField::Find(GetWorld());
    if (!Field)
        return Fail(TEXT("no generation field"));
    const bool bFalling = Self.GetCharacterMovement()->IsFalling();
    // Catches a client without the field's collision: the horse walks on the arena floor under the ground.
    const genfield::Layout& L = Field->Definition().layout;
    const bool bOnField = At.X > L.originX + 100 && At.X < L.originX + L.patchesX * L.patchSize - 100 && At.Y > L.originY + 100 &&
                          At.Y < L.originY + L.patchesY * L.patchSize - 100;
    const double Sunk = Field->SurfaceZ(At) - (At.Z - Self.GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
    if (bOnField && !bFalling && Sunk > 25)
        return Fail(FString::Printf(TEXT("the horse's feet are %.0f cm under the built ground at %s: this client lacks the field's collision"), Sunk,
                                    *At.ToCompactString()));
    if (Leg == 0)
    {
        // Onto the field square to its floodplain-side rim, the gentle way up from the arena, then out
        // beside the marsh. Every spawn slot takes the same climb.
        Self.RequestGait(EHorseGait::Trot);
        const FVector2D Entry(L.originX - 200, Outside.Y);
        bEntered |= FVector2D::Distance(FVector2D(At), Entry) < 100;
        const FVector2D Target = bEntered ? Outside : Entry;
        if (bEntered && FVector2D::Distance(FVector2D(At), Outside) < 80)
            Leg = 1;
        Self.AddMovementInput(FVector(Target - FVector2D(At), 0).GetSafeNormal());
    }
    else if (Leg == 1)
    {
        Self.RequestGait(EHorseGait::Walk);
        const double ToCrest = FVector2D::Distance(FVector2D(At), Crest);
        if (ToCrest > 25)
            Self.AddMovementInput(FVector(Crest - FVector2D(At), 0).GetSafeNormal());
        // Standing on the raised edge (the horse's chest stops it short of the walls, so anywhere from
        // the toe to the rim counts): firm footing, supported, feet on the built surface, dry.
        const double Feet = At.Z - Self.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        const double Surface = Field->SurfaceZ(At);
        const bool bOnEdge = ToCrest < 70 || (D >= G.wetland().toe && D <= M.Rim + 30 && Self.GetVelocity().Size2D() < 40);
        const bool bFirm = bOnEdge && !bFalling && Feature->FootingAt(At) == course::Footing::Firm && FMath::Abs(Feet - Surface) < 30 &&
                           !Feature->WaterAt(At).wet;
        FirmSeconds = bFirm ? FirmSeconds + DeltaTime : 0;
        EdgeNote = FString::Printf(TEXT(" (crest %.0f away, rim %.0f, toe %.0f, speed %.0f, footing %d, feet %.1f vs surface %.1f, wet %d)"), ToCrest,
                                   M.Rim, G.wetland().toe, Self.GetVelocity().Size2D(), int32(Feature->FootingAt(At)), Feet, Surface,
                                   int32(Feature->WaterAt(At).wet));
        if (FirmSeconds > 1.0f)
        {
            bStood = true;
            Leg = 2;
            UE_LOG(LogTemp, Display, TEXT("WatercourseProbe: stood on the firm edge at %s, feet %.1f over the surface %.1f, %.0f cm from the spine"),
                   *At.ToCompactString(), Feet, Surface, D);
        }
    }
    else
    {
        // Into the bog: the walls must hold the horse out.
        Self.RequestGait(EHorseGait::Walk);
        const FVector In = FVector(-M.Normal, 0);
        Self.AddMovementInput(In);
        StillSeconds = Self.GetVelocity().Size2D() < 40 && D < M.Soft + 220 ? StillSeconds + DeltaTime : 0;
        if (StillSeconds > 1.0f)
        {
            // Server corrections could hold a client that lacks the walls, so this client must find them.
            FCollisionQueryParams Query(TEXT("WatercourseProbe"), true, &Self);
            FHitResult Hit;
            const FVector ChestExtent(horse::headOnReach(), horse::kBody[0].ey, horse::kBody[0].ez);
            const FVector Chest = At + FVector(0, 0, 46);
            const bool bHit = GetWorld()->SweepSingleByChannel(Hit, Chest, Chest + In * 25, FQuat(FRotator(0, In.Rotation().Yaw, 0)), ECC_Pawn,
                                                              FCollisionShape::MakeBox(ChestExtent), Query);
            if (!bHit || Hit.GetActor() != Def || !Def->IsWall(Hit.GetComponent()))
                return Fail(FString::Printf(TEXT("held %.0f cm from the marsh's spine, but this client's sweep into the bog hit %s"), D,
                                            bHit && Hit.GetComponent() ? *Hit.GetComponent()->GetName() : TEXT("nothing")));
            return Pass(FString::Printf(TEXT("stood on the firm edge, then the bog refused the horse %.0f cm from its spine (soft within %.0f); "
                                             "sweep hit %s; step %d matches the server"),
                                        D, M.Soft, *Hit.GetComponent()->GetName(), Feature->GetStep()));
        }
    }
    if (FMath::FloorToInt(Elapsed / 5) != FMath::FloorToInt((Elapsed - DeltaTime) / 5))
    {
        FHitResult Below;
        FCollisionQueryParams Ignore(TEXT("WatercourseProbeBelow"), true, &Self);
        const bool bBelow = GetWorld()->LineTraceSingleByChannel(Below, At + FVector(0, 0, 400), At - FVector(0, 0, 400), ECC_Pawn, Ignore);
        UE_LOG(LogTemp, Display, TEXT("WatercourseProbe: leg %d at %s, %.0f cm from the marsh's spine, %.0f s, surface %.1f, below %s at %.1f, mode %d%s"),
               Leg, *At.ToCompactString(), D, Elapsed, Field->SurfaceZ(At), bBelow && Below.GetComponent() ? *Below.GetComponent()->GetPathName() : TEXT("nothing"),
               Below.ImpactPoint.Z, int32(Self.GetCharacterMovement()->MovementMode.GetValue()), *EdgeNote);
    }
    if (Elapsed > WatercourseProbeTimeout)
        Fail(FString::Printf(TEXT("leg %d at %s, %.0f cm from the marsh's spine after %.0f s%s%s"), Leg, *At.ToCompactString(), D, Elapsed,
                             bStood ? TEXT(", stood on the edge") : TEXT(""), *EdgeNote));
}
