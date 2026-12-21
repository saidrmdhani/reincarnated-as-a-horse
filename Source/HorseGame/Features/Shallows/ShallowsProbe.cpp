#include "Features/Shallows/ShallowsProbe.h"

#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/Shallows/ShallowsActor.h"
#include "Features/TidalCoast/TidalCoastActor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerState.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Pasture.h"

namespace
{
// test-server.sh stops clients 90 s after launch, about 70 s after they join: report before that.
constexpr float ShallowsProbeTimeout = 62;
constexpr double ShallowsProbeReach = 300;

bool ShallowsProbeLate() { return FParse::Param(FCommandLine::Get(), TEXT("ShallowsProbeLate")); }

AHorseRunner* ShallowsProbePeer(UWorld* World, const AHorseRunner& Self)
{
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (*It != &Self)
            return *It;
    return nullptr;
}

// What a patch should show at a detail: every planned colony that draws there, in plan order.
TArray<uint64> ShallowsProbeExpected(const shallows::PatchPlan& Plan, bool bNear)
{
    TArray<uint64> Out;
    const shallows::Detail D = bNear ? shallows::Detail::Near : shallows::Detail::Far;
    for (const shallows::Colony& C : Plan.colonies)
    {
        if (shallows::niche(C.kind).anchor == shallows::Anchor::Floating)
        {
            if (bNear)
                Out.Add(C.id);
            continue;
        }
        lowpoly::Shape S;
        shallows::shape(S, C, C.z, D);
        if (!S.empty())
            Out.Add(C.id);
    }
    return Out;
}

FIntPoint ShallowsProbeShelf(const coast::Ground& G, FVector2D& OutAt)
{
    const coast::P2 P = G.lowRoute().p[2];
    OutAt = FVector2D(P.x, P.y);
    const genfield::Layout& L = G.layout();
    return FIntPoint(int32((P.x - L.originX) / L.patchSize), int32((P.y - L.originY) / L.patchSize));
}
} // namespace

bool UShallowsProbe::Ready()
{
    UShallowsFeature* Feature = GetWorld()->GetSubsystem<UShallowsFeature>();
    const AShallows* Def = AShallows::Find(GetWorld());
    if (!Feature || !Def || !Feature->IsReady() || !Feature->DigestsMatch())
    {
        if (Elapsed > ShallowsProbeTimeout - 5)
            Fail(FString::Printf(TEXT("the shallows never matched the server here (ready %d, digest %016llx vs %016llx); enable GenerationField, TidalCoast "
                                      "and Shallows with -FieldPatches=4x4"),
                                 Feature && Feature->IsReady(), Feature ? Feature->GetDigest() : 0ull, Def ? Def->GetServerPlanned().Digest : 0ull));
        return false;
    }
    if (bChecked)
        return true;
    const coast::Ground& G = *Feature->GetCoast();
    const std::vector<shallows::PatchPlan>& Plans = *Feature->GetPlans();
    const shallows::Census& Counts = Feature->GetCensus();
    // Catches a client that planned a different set, or built a different number of trunks.
    if (Counts.total != Def->GetServerPlanned().Colonies || Counts.trunks != Def->GetServerPlanned().Trunks || Def->TrunkCount() != Counts.trunks ||
        Counts.trunks == 0)
        return Fail(FString::Printf(TEXT("%d colonies and %d trunk colliders here, %d planned trunks; the server planned %d colonies and %d trunks"), Counts.total,
                                    Def->TrunkCount(), Counts.trunks, Def->GetServerPlanned().Colonies, Def->GetServerPlanned().Trunks)),
               false;
    // Catches a client without the trunks' collision: its own trace must stop on one.
    const shallows::Colony* Trunk = nullptr;
    for (const shallows::PatchPlan& P : Plans)
        for (const shallows::Colony& C : P.colonies)
            if (!Trunk && shallows::hasTrunk(C.kind))
                Trunk = &C;
    if (Trunk)
    {
        FHitResult Hit;
        const FVector From(Trunk->x, Trunk->y, Trunk->z + 400), To(Trunk->x, Trunk->y, Trunk->z - 50);
        if (!GetWorld()->LineTraceSingleByChannel(Hit, From, To, ECC_Pawn) || !Def->IsTrunk(Hit.GetComponent()))
            return Fail(FString::Printf(TEXT("a trace down on the %s at %.0f, %.0f hit %s, not its trunk"), UTF8_TO_TCHAR(shallows::name(Trunk->kind)), Trunk->x,
                                        Trunk->y, Hit.GetComponent() ? *Hit.GetComponent()->GetName() : TEXT("nothing"))),
                   false;
    }
    // Catches life in a barren patch, and a barren check with nothing to exclude.
    const ShallowsArt::FRequest Request = Def->GetRequest();
    if (Request.Barren.IsEmpty() && !ShallowsProbeLate())
        return Fail(TEXT("run with -ShallowsBarren=X,Y so the probe can check a barren patch")), false;
    shallows::Settings Living = Feature->GetSettings();
    Living.life.barren.clear();
    shallows::Planner Unbarred(std::shared_ptr<const coast::Ground>(std::shared_ptr<const coast::Ground>(), &G), Living);
    const AShallowsKit* Kit = Feature->GetKit();
    for (const FIntPoint& B : Request.Barren)
    {
        const int32 Index = B.Y * G.layout().patchesX + B.X;
        if (Index < 0 || Index >= int32(Plans.size()))
            return Fail(FString::Printf(TEXT("-ShallowsBarren=%d,%d is outside the field"), B.X, B.Y)), false;
        const size_t Would = Unbarred.plan(B.X, B.Y).colonies.size();
        if (!Plans[size_t(Index)].colonies.empty() || (Kit && Kit->ShownIds(B.X, B.Y).Num()) || Would == 0)
            return Fail(FString::Printf(TEXT("barren patch %d,%d: %d planned and %d shown here; %d without the flag"), B.X, B.Y,
                                        int32(Plans[size_t(Index)].colonies.size()), Kit ? Kit->ShownIds(B.X, B.Y).Num() : -1, int32(Would))),
                   false;
    }
    // Catches a kit that shows stale, missing or doubled colonies for a patch's detail.
    if (!Kit)
        return Fail(TEXT("no shallows kit on this client")), false;
    for (const shallows::PatchPlan& P : Plans)
    {
        const TArray<uint64> Shown = Kit->ShownIds(P.px, P.py);
        if (Shown != ShallowsProbeExpected(P, Kit->IsNear(P.px, P.py)))
            return Fail(FString::Printf(TEXT("patch %d,%d (%s) shows %d colonies, its plan %d"), P.px, P.py, Kit->IsNear(P.px, P.py) ? TEXT("near") : TEXT("far"),
                                        Shown.Num(), ShallowsProbeExpected(P, Kit->IsNear(P.px, P.py)).Num())),
                   false;
    }
    UE_LOG(LogTemp, Display, TEXT("ShallowsProbe: %d colonies, %d trunks, digest %016llx matches the server; %d barren patches empty; kit shows %d triangles"),
           Counts.total, Counts.trunks, Feature->GetDigest(), Request.Barren.Num(), Kit->TriangleCount());
    bChecked = true;
    return true;
}

bool UShallowsProbe::Follow(AHorseRunner& Self, const TArray<FVector2D>& Path, int32& Index, float Reach)
{
    const FVector2D At(Self.GetActorLocation());
    while (Index < Path.Num() - 1 && FVector2D::Distance(At, Path[Index]) < Reach)
        ++Index;
    if (Index >= Path.Num() || (Index == Path.Num() - 1 && FVector2D::Distance(At, Path[Index]) < Reach))
        return true;
    Self.AddMovementInput(FVector(Path[Index] - At, 0).GetSafeNormal());
    return false;
}

void UShallowsProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    if (!Ready())
        return;
    const coast::Ground& G = *GetWorld()->GetSubsystem<UShallowsFeature>()->GetCoast();
    FVector2D Shelf;
    ShallowsProbeShelf(G, Shelf);
    const double D = FVector2D::Distance(FVector2D(Peer.GetActorLocation()), Shelf);
    if (bAway && D < ShallowsProbeReach + 60) // Remote horses are interpolated.
        ++Visits, bAway = false;
    if (D > 2500)
        bAway = true;
}

void UShallowsProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    if (!Ready())
        return;
    UShallowsFeature* Feature = GetWorld()->GetSubsystem<UShallowsFeature>();
    if (ShallowsProbeLate())
        return Pass(FString::Printf(TEXT("late joiner rebuilt the server's %d colonies and %d trunks (digest %016llx) from the replicated request"),
                                    Feature->GetCensus().total, Feature->GetCensus().trunks, Feature->GetDigest()));
    const AHorseRunner* Peer = ShallowsProbePeer(GetWorld(), Self);
    const APlayerState* Mine = Self.GetPlayerState();
    const APlayerState* Theirs = Peer ? Peer->GetPlayerState() : nullptr;
    if (!Peer || !Mine || !Theirs)
        return;
    if (Mine->GetPlayerId() > Theirs->GetPlayerId())
    {
        // The second rider watches the first come back to the shelf.
        const auto* Watcher = Peer->FindComponentByClass<UShallowsProbe>();
        if (Watcher && Watcher->ShelfVisits() >= 2)
            Pass(FString::Printf(TEXT("shallows match the server (%d colonies, digest %016llx); watched the other rider reach the shelf %d times"),
                                 Feature->GetCensus().total, Feature->GetDigest(), Watcher->ShelfVisits()));
        else if (Elapsed > ShallowsProbeTimeout)
            Fail(FString::Printf(TEXT("watched the other rider reach the shelf %d times"), Watcher ? Watcher->ShelfVisits() : -1));
        return;
    }
    const AGenerationField* Field = AGenerationField::Find(GetWorld());
    AShallowsKit* Kit = Feature->GetKit();
    if (!Field || !Kit)
        return Fail(TEXT("no generation field or shallows kit"));
    const coast::Ground& G = *Feature->GetCoast();
    const FVector At = Self.GetActorLocation();
    // Catches a client without the field's collision: the horse walks on the arena floor under the ground.
    const genfield::Layout& L = G.layout();
    const bool bOnField = At.X > L.originX + 100 && At.X < L.originX + L.patchesX * L.patchSize - 100 && At.Y > L.originY + 100 &&
                          At.Y < L.originY + L.patchesY * L.patchSize - 100;
    const double Sunk = Field->SurfaceZ(At) - (At.Z - Self.GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
    if (bOnField && !Self.GetCharacterMovement()->IsFalling() && Sunk > 25)
        return Fail(FString::Printf(TEXT("the horse's feet are %.0f cm under the built ground at %s"), Sunk, *At.ToCompactString()));
    FVector2D Shelf;
    const FIntPoint Patch = ShallowsProbeShelf(G, Shelf);
    const coast::P2 Entry = G.entry(), High0 = G.highRoute().p.front();
    const coast::Line Low = G.lowRoute();
    const FVector2D E(Entry.x, Entry.y), H(High0.x, High0.y), L0(Low.p[0].x, Low.p[0].y), L1(Low.p[1].x, Low.p[1].y);
    const shallows::PatchPlan& Plan = (*Feature->GetPlans())[size_t(Patch.Y * L.patchesX + Patch.X)];
    Self.RequestGait(EHorseGait::Canter);
    if (Leg == 0)
    {
        // In over the dunes and down the beach onto the low-tide shelf.
        if (Follow(Self, {E, H, L0, L1, Shelf}, Waypoint, 110))
        {
            if (!Kit->IsNear(Patch.X, Patch.Y))
                return Fail(FString::Printf(TEXT("on the shelf, but its patch %d,%d is not in the near ring"), Patch.X, Patch.Y));
            FirstVisit = Kit->ShownIds(Patch.X, Patch.Y);
            RebuildsAtFirst = Kit->RebuildCount();
            if (FirstVisit != ShallowsProbeExpected(Plan, true) || FirstVisit.IsEmpty())
                return Fail(FString::Printf(TEXT("first visit: the shelf shows %d colonies, its plan %d"), FirstVisit.Num(), int32(Plan.colonies.size())));
            UE_LOG(LogTemp, Display, TEXT("ShallowsProbe: first visit to the shelf (patch %d,%d at step %d): %d colonies shown"), Patch.X, Patch.Y,
                   GetWorld()->GetSubsystem<UTidalCoastFeature>()->GetStep(), FirstVisit.Num());
            Leg = 1, Waypoint = 0;
        }
    }
    else if (Leg == 1)
    {
        // Back out over the landward rim until the shelf's patch drops out of the near ring.
        Self.RequestGait(EHorseGait::Gallop);
        const bool bOut = Follow(Self, {L1, L0, H, E}, Waypoint, 110);
        bWentFar |= !Kit->IsNear(Patch.X, Patch.Y);
        if (bOut && bWentFar)
            Leg = 2, Waypoint = 0;
        else if (bOut)
            return Fail(FString::Printf(TEXT("at the landward entry the shelf's patch %d,%d still shows near detail"), Patch.X, Patch.Y));
    }
    else if (Follow(Self, {H, L0, L1, Shelf}, Waypoint, 110))
    {
        // Back on the shelf: the same colonies, once each, rebuilt rather than kept.
        const TArray<uint64> Again = Kit->ShownIds(Patch.X, Patch.Y);
        TSet<uint64> Unique(Again);
        if (!Kit->IsNear(Patch.X, Patch.Y) || Again != FirstVisit || Unique.Num() != Again.Num() || Kit->RebuildCount() <= RebuildsAtFirst)
            return Fail(FString::Printf(TEXT("revisit: %d shown (%d unique), %d on the first visit, near %d, %d rebuilds since"), Again.Num(), Unique.Num(),
                                        FirstVisit.Num(), Kit->IsNear(Patch.X, Patch.Y), Kit->RebuildCount() - RebuildsAtFirst));
        return Pass(FString::Printf(TEXT("revisited the low-tide shelf (patch %d,%d) after it dropped to silhouettes: the same %d colonies, once each, "
                                         "%d patch rebuilds between; %d colonies and %d trunks match the server"),
                                    Patch.X, Patch.Y, Again.Num(), Kit->RebuildCount() - RebuildsAtFirst, Feature->GetCensus().total,
                                    Feature->GetCensus().trunks));
    }
    if (FMath::FloorToInt(Elapsed / 5) != FMath::FloorToInt((Elapsed - DeltaTime) / 5))
        UE_LOG(LogTemp, Display, TEXT("ShallowsProbe: leg %d waypoint %d at %s, shelf patch %s, %.0f s"), Leg, Waypoint, *At.ToCompactString(),
               Kit->IsNear(Patch.X, Patch.Y) ? TEXT("near") : TEXT("far"), Elapsed);
    if (Elapsed > ShallowsProbeTimeout)
        Fail(FString::Printf(TEXT("leg %d waypoint %d at %s after %.0f s"), Leg, Waypoint, *At.ToCompactString(), Elapsed));
}
