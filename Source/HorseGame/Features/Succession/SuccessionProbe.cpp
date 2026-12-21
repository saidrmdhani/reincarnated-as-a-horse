#include "Features/Succession/SuccessionProbe.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/Succession/SuccessionActor.h"
#include "GameFramework/PlayerState.h"
#include "Pasture.h"

namespace
{
AHorseRunner* SuccessionProbePeer(UWorld* World, const AHorseRunner& Self)
{
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (*It != &Self)
            return *It;
    return nullptr;
}

// Where the first rider heads before choosing a flower: the meadow north of the path's shoulder,
// clear of the keep-out and the hill.
constexpr double SuccessionProbeU = 600, SuccessionProbeV = 900;

// The flower in the meadow patch with the most flowering neighbours within a metre, off the trail,
// nearest the preferred spot on ties. A rider stopping on it has it within reach of the muzzle.
// Spots grazed this season (a ledger saved by an earlier run) are skipped: the server would refuse.
bool SuccessionProbeFlower(const ASuccession& Surface, const genfield::Field& Field, FVector2D& Out)
{
    const succession::Ledger& Ledger = Surface.CurrentLedger();
    auto GrazedNow = [&](double X, double Y) {
        for (const succession::Disturbance& D : Ledger.disturbances)
            if (D.kind == succession::Disturb::Graze && D.season == Ledger.season && FVector2D(D.x - X, D.y - Y).Size() < 2 * succession::kGrazeRadius)
                return true;
        return false;
    };
    const double PreferX = Field.layout.originX + SuccessionProbeU, PreferY = Field.layout.originY + SuccessionProbeV;
    int32 Best = -1;
    double BestDistance = 0;
    for (const succession::PatchLife& Life : Surface.Lives())
    {
        if (!(Life.patch == genfield::PatchId{0, 0}))
            continue;
        for (const succession::Cover& C : Life.cover)
        {
            if (C.layer != biome::Flowers || !C.showing || genfield::sample(Field, C.x, C.y).path > 0.05)
                continue;
            if (C.y < Field.layout.originY + 150 || C.y > Field.layout.originY + Field.layout.patchSize - 150 || GrazedNow(C.x, C.y))
                continue; // Keep the horse on the field.
            int32 Near = 0;
            for (const succession::Cover& O : Life.cover)
                Near += O.layer == biome::Flowers && O.showing && FVector2D(O.x - C.x, O.y - C.y).Size() < 100;
            const double Distance = FVector2D(C.x - PreferX, C.y - PreferY).Size();
            if (Near > Best || (Near == Best && Distance < BestDistance))
                Best = Near, BestDistance = Distance, Out = FVector2D(C.x, C.y);
        }
    }
    return Best >= 0;
}
} // namespace

void USuccessionProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    auto* Field = AGenerationField::Find(GetWorld());
    auto* Surface = ASuccession::Find(GetWorld());
    auto* Peer = SuccessionProbePeer(GetWorld(), Self);
    auto* Grazer = Self.FindComponentByClass<USuccessionGrazer>();
    if (!Field || !Field->IsBuilt() || !Surface || !Peer || !Grazer || !Surface->MatchesAuthority())
    {
        // Only the first match has a deadline here: later rebuilds are bounded by the stuck check.
        if (Role < 0 && Elapsed > 45)
            Fail(FString::Printf(TEXT("the living surface never matched the server (field %d, surface %d, built %d, grazer %d, life %016llx vs %016llx); enable GenerationField and Succession on every process"),
                                 Field && Field->IsBuilt(), Surface != nullptr, Surface && Surface->IsBuilt(), Grazer != nullptr,
                                 Surface ? (unsigned long long)Surface->LifeDigest() : 0ull, Surface ? (unsigned long long)Surface->AuthorityDigest() : 0ull));
        return;
    }
    if (Role < 0)
    {
        const APlayerState* Mine = Self.GetPlayerState();
        const APlayerState* Theirs = Peer->GetPlayerState();
        if (!Mine || !Theirs)
            return;
        Role = Mine->GetPlayerId() < Theirs->GetPlayerId() ? 0 : 1;
        InitialLedger = Surface->AuthorityLedgerDigest();
        InitialDisturbances = int32(Surface->CurrentLedger().disturbances.size());
        PhaseStart = Elapsed;
        UE_LOG(LogTemp, Display, TEXT("SuccessionProbe: role %d, season %u, %d solids, life %016llx"), Role, Surface->CurrentLedger().season,
               Surface->SolidCount(), (unsigned long long)Surface->LifeDigest());
    }
    if (Elapsed > 100)
        return Fail(FString::Printf(TEXT("role %d stuck in phase %d (last answer '%s')"), Role, Phase, *Grazer->LastAnswer));
    const succession::Ledger& Ledger = Surface->CurrentLedger();
    auto Next = [&] { ++Phase, PhaseStart = Elapsed; };

    if (Role == 1)
    {
        if (Phase == 0)
        {
            // From the arena floor, before the field: the server must refuse. Wait for the horse to
            // settle, or the client refuses locally and nothing reaches the server.
            if (Grazer->Refusal())
                return;
            Grazer->RequestGraze();
            return Next();
        }
        if (Phase == 1)
        {
            if (Grazer->Answers < 1)
                return;
            if (Grazer->LastAnswer != TEXT("outside the living surface"))
                return Fail(FString::Printf(TEXT("a bite off the field was answered '%s', expected the server's refusal"), *Grazer->LastAnswer));
            if (Grazer->RefusedBites() != 1 || Grazer->AcceptedBites() != 0)
                return Fail(TEXT("the refusal was not counted on the server"));
            return Next();
        }
        // Watch the peer's bite arrive and grow it to the server's digest.
        const auto* Theirs = Peer->FindComponentByClass<USuccessionGrazer>();
        if (int32(Ledger.disturbances.size()) <= InitialDisturbances || !Theirs || Theirs->AcceptedBites() < 1)
            return;
        if (Surface->AuthorityLedgerDigest() == InitialLedger)
            return Fail(TEXT("the peer's bite was accepted but the ledger did not change"));
        return Pass(FString::Printf(TEXT("refused off the field, saw the peer's bite (%d accepted, %d refused) and grew season %u with %d disturbances to the server's life %016llx"),
                                    Theirs->AcceptedBites(), Theirs->RefusedBites(), Ledger.season, int32(Ledger.disturbances.size()),
                                    (unsigned long long)Surface->LifeDigest()));
    }

    // Role 0: walk onto the meadow, stop, bite twice.
    const FVector At = Self.GetActorLocation();
    if (Flower.IsZero() && !SuccessionProbeFlower(*Surface, Field->Definition(), Flower))
        return Fail(TEXT("no flowering plant in the meadow patch to graze"));
    const FVector Target(Flower.X, Flower.Y, At.Z);
    if (Phase == 0)
    {
        const FVector To = Target - At;
        if (To.Size2D() > 30)
        {
            Self.RequestGait(To.Size2D() > 600 ? EHorseGait::Gallop : EHorseGait::Walk);
            Self.AddMovementInput(FVector(To.X, To.Y, 0).GetSafeNormal());
            return;
        }
        // Stand still: the muzzle lands within 90 cm of the spot, all of it meadow.
        if (Self.GetVelocity().Size2D() > 20)
            return;
        Grazer->RequestGraze();
        return Next();
    }
    if (Phase == 1)
    {
        if (Grazer->Answers < 1)
            return;
        if (Grazer->LastAnswer != TEXT("grazed"))
            return Fail(FString::Printf(TEXT("the first bite at (%.0f, %.0f) was refused: %s"), Grazer->Muzzle().X, Grazer->Muzzle().Y, *Grazer->LastAnswer));
        Eaten = Grazer->LastEaten;
        return Next();
    }
    if (Phase == 2)
    {
        // Bite the same spot again once the horse has chewed and the bite is grown everywhere, so
        // the only possible refusal left is the ledger's.
        if (Elapsed - PhaseStart < SuccessionChewSeconds + 0.5 || Surface->AuthorityLedgerDigest() == InitialLedger)
            return;
        Grazer->RequestGraze();
        return Next();
    }
    if (Phase == 3)
    {
        if (Grazer->Answers < 2)
            return;
        if (!Grazer->LastAnswer.Contains(TEXT("already grazed")))
            return Fail(FString::Printf(TEXT("a second bite on the same spot was answered '%s'"), *Grazer->LastAnswer));
        if (Grazer->LastEaten != 0)
            return Fail(FString::Printf(TEXT("the refused repeat still ate %016llx"), (unsigned long long)Grazer->LastEaten));
        return Next();
    }
    // The bite must be in this client's grown ledger, digests equal to the server's, the eaten plant
    // gone and the grass around the muzzle cropped.
    if (int32(Ledger.disturbances.size()) != InitialDisturbances + 1 || Surface->AuthorityLedgerDigest() == InitialLedger)
        return;
    if (Grazer->AcceptedBites() != 1 || Grazer->RefusedBites() != 1)
        return Fail(FString::Printf(TEXT("server counted %d accepted and %d refused bites, expected 1 and 1"), Grazer->AcceptedBites(), Grazer->RefusedBites()));
    const succession::Disturbance& Bite = Ledger.disturbances.back();
    int32 Cropped = 0;
    for (const succession::PatchLife& Life : Surface->Lives())
    {
        if (Eaten && (Life.findCover(Eaten) || Life.findTree(Eaten)))
            return Fail(FString::Printf(TEXT("the eaten plant %016llx still grows here"), (unsigned long long)Eaten));
        for (const succession::Cover& C : Life.cover)
            Cropped += C.grazed && FVector2D(C.x - Bite.x, C.y - Bite.y).Size() < Bite.radius;
    }
    if (Cropped == 0)
        return Fail(TEXT("no grass around the bite was cropped"));
    if (Eaten == 0)
        return Fail(FString::Printf(TEXT("the bite beside the flower at (%.0f, %.0f) ate nothing"), Flower.X, Flower.Y));
    Pass(FString::Printf(TEXT("grazed at (%.0f, %.0f), ate %016llx, %d clumps cropped; the repeat was refused; life %016llx matches the server"),
                         Bite.x, Bite.y, (unsigned long long)Eaten, Cropped, (unsigned long long)Surface->LifeDigest()));
}
