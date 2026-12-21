#include "Features/AlpinePass/AlpinePassProbe.h"

#include "Components/CapsuleComponent.h"
#include "EngineUtils.h"
#include "Features/AlpinePass/AlpinePassActor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerState.h"
#include "Pasture.h"

namespace
{
AHorseRunner* AlpineProbePeer(UWorld* World, const AHorseRunner& Self)
{
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (*It != &Self)
            return *It;
    return nullptr;
}

// The top of the icefall's switchbacks: the rider turns back here.
constexpr int32 AlpineProbeTop = 8;
} // namespace

bool UAlpinePassProbe::Ride(AHorseRunner& Self, float DeltaTime, bool bDown)
{
    const AAlpinePass* Alpine = AAlpinePass::Find(GetWorld());
    const alpine::Pass& P = *Alpine->GetPass();
    const auto& Route = P.route();
    // Up: a point on the arena floor in front of the entrance, then the route to the top.
    // Down: back along the route to the forest.
    TArray<FVector2D> Targets;
    if (!bDown)
    {
        Targets.Add(FVector2D(Route[0].x, Route[0].y + 400));
        for (int32 I = 0; I <= AlpineProbeTop; ++I)
            Targets.Add(FVector2D(Route[I].x, Route[I].y));
    }
    else
        for (int32 I = AlpineProbeTop - 1; I >= 1; --I)
            Targets.Add(FVector2D(Route[I].x, Route[I].y));
    if (Target >= Targets.Num())
        return true;
    const FVector At = Self.GetActorLocation();
    const FVector2D To = Targets[Target] - FVector2D(At);
    const float Distance = To.Size();
    if (Distance < 140)
    {
        ++Target;
        BestDistance = 1e9f, BestAt = Elapsed;
        return Target >= Targets.Num();
    }
    if (Distance < BestDistance - 50)
        BestDistance = Distance, BestAt = Elapsed;
    else if (Elapsed - BestAt > 8)
    {
        Fail(FString::Printf(TEXT("blocked on the way %s at (%.0f, %.0f, %.0f), %.0f cm from turn %d"), bDown ? TEXT("down") : TEXT("up"), At.X, At.Y, At.Z, Distance,
                             Target));
        return false;
    }
    // Gallop the long straights, trot into the turns.
    Self.RequestGait(Distance > 700 ? EHorseGait::Gallop : Distance > 300 ? EHorseGait::Canter : EHorseGait::Trot);
    Self.AddMovementInput(FVector(To.X, To.Y, 0).GetSafeNormal());

    // The hooves stand on the surface the pass describes: the drawn surface is the collision.
    const UCharacterMovementComponent* Move = Self.GetCharacterMovement();
    const alpine::Layout& L = P.layout();
    const bool bWell = At.X > L.originX + 200 && At.X < L.originX + L.length - 200 && At.Y > L.originY + 200 && At.Y < L.originY + L.width - 200;
    alpine::Spot S;
    if (Move && !Move->IsFalling() && bWell && Alpine->SpotAt(At, S))
    {
        ++Grounded;
        const double Bottom = At.Z - Self.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        const double Gap = Bottom - S.surface;
        WorstGap = FMath::Max(WorstGap, FMath::Abs(Gap));
        OffSurface = Gap > 25 || Gap < -15 ? OffSurface + 1 : 0;
        if (OffSurface > 5)
        {
            Fail(FString::Printf(TEXT("the horse stands %.0f cm off the drawn surface at (%.0f, %.0f) on %s: collision and visuals disagree"), Gap, At.X, At.Y,
                                 UTF8_TO_TCHAR(alpine::kindName(S.kind))));
            return false;
        }
        const int32 Tile = FMath::Clamp(int32((At.X - L.originX) / L.tile), 0, int32(L.cells.size()) - 1);
        if (LastTile >= 0 && Tile != LastTile && L.cells[size_t(Tile)] != L.cells[size_t(LastTile)])
        {
            ++SeamsCrossed;
            WorstSeamGap = FMath::Max(WorstSeamGap, FMath::Abs(Gap));
        }
        LastTile = Tile;
    }
    return false;
}

void UAlpinePassProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    AAlpinePass* Alpine = AAlpinePass::Find(GetWorld());
    AHorseRunner* Peer = AlpineProbePeer(GetWorld(), Self);
    UAlpinePassRider* Rider = Self.FindComponentByClass<UAlpinePassRider>();
    if (Elapsed > 75)
        return Fail(FString::Printf(TEXT("role %d stuck in phase %d at turn %d, leader top %.0f, leader x %.0f (pass built %d, matches %d, spells %d, refusals %d, last answer '%s')"),
                                    Role, Phase, Target, PeerTop, Peer ? Peer->GetActorLocation().X : 0.0, Alpine && Alpine->IsBuilt(), Alpine && Alpine->MatchesAuthority(), Alpine ? Alpine->SpellCount() : -1,
                                    Alpine ? Alpine->RefusalCount() : -1, Rider ? *Rider->LastAnswer : TEXT("")));
    if (Role < 0)
    {
        if (!Alpine || !Peer || !Rider || !Alpine->MatchesAuthority())
        {
            if (Elapsed > 45)
                Fail(FString::Printf(TEXT("the pass never matched the server (pass %d, built %d, digest %016llx vs %016llx); enable AlpinePass on every process"),
                                     Alpine != nullptr, Alpine && Alpine->IsBuilt(), Alpine ? (unsigned long long)Alpine->LocalDigest() : 0ull,
                                     Alpine ? (unsigned long long)Alpine->AuthorityDigest() : 0ull));
            return;
        }
        const APlayerState* Mine = Self.GetPlayerState();
        const APlayerState* Theirs = Peer->GetPlayerState();
        if (!Mine || !Theirs)
            return;
        Role = Mine->GetPlayerId() < Theirs->GetPlayerId() ? 0 : 1;
        ExposedBefore = Alpine->ExposedCrevasses();
        PhaseStart = Elapsed, BestAt = Elapsed;
        UE_LOG(LogTemp, Display, TEXT("AlpinePassProbe: role %d, %d exposed crevasses, digest %016llx"), Role, ExposedBefore, (unsigned long long)Alpine->LocalDigest());
        // The ride starts in snow-free forest.
        alpine::Spot Forest;
        const auto& R = Alpine->GetPass()->route();
        if (!Alpine->SpotAt(FVector(R[1].x, R[1].y, 0), Forest) || Forest.snow > 0)
            return Fail(TEXT("the ride does not start in snow-free forest"));
        if (Alpine->SpellCount() != 0)
            return Fail(TEXT("the pass already has spells; the probe needs a fresh server"));
    }
    auto Next = [&] { ++Phase, PhaseStart = Elapsed, Target = 0, BestDistance = 1e9f, BestAt = Elapsed; };

    if (Role == 1)
    {
        // Watch() runs on the peer horse's own probe component, not this one: follow the leader here.
        if (Peer)
        {
            PeerTop = FMath::Max(PeerTop, Peer->GetActorLocation().Z);
            bPeerClimbed = bPeerClimbed || PeerTop > Alpine->GetPass()->route()[AlpineProbeTop].z - 100;
        }
        // Wait for the leader's thaw to arrive, the refusal to be counted and the leader to return.
        if (Alpine->SpellCount() < 1 || !Alpine->MatchesAuthority() || Alpine->RefusalCount() < 1 || !bPeerClimbed || !Peer)
            return;
        if (Peer->GetActorLocation().X > Alpine->GetPass()->xOf(0.25))
            return;
        if (Alpine->ExposedCrevasses() <= ExposedBefore)
            return Fail(FString::Printf(TEXT("the thaw arrived but exposed no crevasse (%d before, %d after)"), ExposedBefore, Alpine->ExposedCrevasses()));
        return Pass(FString::Printf(TEXT("saw the leader climb to %.0f cm and return, the thaw rebuilt to the server's digest %016llx (%d -> %d exposed crevasses, "
                                         "water residual %.3g) and %d refusal counted"),
                                    PeerTop, (unsigned long long)Alpine->LocalDigest(), ExposedBefore, Alpine->ExposedCrevasses(), Alpine->AuthorityResidual(),
                                    Alpine->RefusalCount()));
    }

    if (Phase == 0)
    {
        if (Ride(Self, DeltaTime, false))
        {
            UE_LOG(LogTemp, Display, TEXT("AlpinePassProbe: at the top, Z %.0f, worst surface gap %.1f cm over %d grounded frames"), Self.GetActorLocation().Z, WorstGap,
                   Grounded);
            Rider->RequestSpell(uint8(alpine::Spell::Thaw), 40, 6);
            Rider->RequestSpell(uint8(alpine::Spell::Thaw), 40, 6); // Too soon: the server must refuse it.
            Next();
        }
        return;
    }
    if (Phase == 1)
    {
        Self.RequestGait(EHorseGait::Walk);
        if (Rider->Answers < 2)
            return;
        if (Rider->Accepted != 1 || Rider->LastAnswer != TEXT("one spell every 3 s"))
            return Fail(FString::Printf(TEXT("expected one accepted thaw and one refusal, got %d accepted, last answer '%s'"), Rider->Accepted, *Rider->LastAnswer));
        if (Alpine->SpellCount() != 1 || !Alpine->MatchesAuthority())
            return;
        if (Alpine->ExposedCrevasses() <= ExposedBefore)
            return Fail(FString::Printf(TEXT("a thaw exposed no crevasse (%d before, %d after)"), ExposedBefore, Alpine->ExposedCrevasses()));
        if (FMath::Abs(Alpine->AuthorityResidual()) > 1e-6 || FMath::Abs(Alpine->GetPass()->ice().water.residual()) > 1e-6)
            return Fail(TEXT("water is not conserved through the thaw"));
        return Next();
    }
    if (Phase == 2)
    {
        if (!Ride(Self, DeltaTime, true))
            return;
        alpine::Spot End;
        if (!Alpine->SpotAt(Self.GetActorLocation(), End) || End.snow > 0)
            return Fail(TEXT("the ride back did not end in snow-free forest"));
        if (SeamsCrossed < 4)
            return Fail(FString::Printf(TEXT("crossed only %d detail seams"), SeamsCrossed));
        return Pass(FString::Printf(TEXT("rode forest to snow and back after a thaw: %d grounded frames within %.1f cm of the drawn surface, %d detail seams (worst %.1f cm), "
                                         "refusal counted, %d -> %d exposed crevasses, digest %016llx matches the server"),
                                    Grounded, WorstGap, SeamsCrossed, WorstSeamGap, ExposedBefore, Alpine->ExposedCrevasses(), (unsigned long long)Alpine->LocalDigest()));
    }
}
