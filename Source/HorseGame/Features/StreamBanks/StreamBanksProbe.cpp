#include "Features/StreamBanks/StreamBanksProbe.h"

#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/StreamBanks/StreamBanksActor.h"
#include "Features/StreamFord/StreamFordActor.h"
#include "GameFramework/PlayerState.h"
#include "Pasture.h"
#include "Foundation/HorseBody.h"

namespace
{
AHorseRunner* StreamBanksProbePeer(UWorld* World, const AHorseRunner& Self)
{
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (*It != &Self)
            return *It;
    return nullptr;
}

constexpr float StreamBanksProbeTimeout = 70;
} // namespace

bool UStreamBanksProbe::CheckDigest()
{
    const AStreamBanks* Banks = AStreamBanks::Find(GetWorld());
    if (!Banks || !Banks->IsBuilt() || Banks->ServerSolidDigest() == 0)
    {
        if (Elapsed > 40)
            Fail(TEXT("the stream banks never built here or the server's digest never arrived; enable GenerationField, StreamFord and StreamBanks with -FieldPatches=3x2"));
        return false;
    }
    if (Banks->LocalDigest() != Banks->ServerSolidDigest())
    {
        Fail(FString::Printf(TEXT("this client's bank solids %016llx differ from the server's %016llx"),
                             static_cast<unsigned long long>(Banks->LocalDigest()), static_cast<unsigned long long>(Banks->ServerSolidDigest())));
        return false;
    }
    bDigestMatched = true;
    return true;
}

void UStreamBanksProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    CheckDigest();
}

void UStreamBanksProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    const AHorseRunner* Peer = StreamBanksProbePeer(GetWorld(), Self);
    if (!Peer || !CheckDigest())
        return;
    const AStreamBanks* Banks = AStreamBanks::Find(GetWorld());
    if (!Banks->HasLandmark())
        return Fail(TEXT("the banks have no landmark boulder"));
    const APlayerState* Mine = Self.GetPlayerState();
    const APlayerState* Theirs = Peer->GetPlayerState();
    if (!Mine || !Theirs)
        return;
    const auto* Watcher = Peer->FindComponentByClass<UStreamBanksProbe>();
    const bool bPeerMatched = Watcher && Watcher->DigestMatched();
    if (Mine->GetPlayerId() > Theirs->GetPlayerId())
    {
        // The second rider only proves its solids match; the first rides into the landmark.
        if (bPeerMatched)
            Pass(TEXT("bank solids match the server's on both views"));
        else if (Elapsed > StreamBanksProbeTimeout)
            Fail(TEXT("the watched copy never matched the server's digest"));
        return;
    }
    const FVector Target = Banks->LandmarkLocation();
    const FVector At = Self.GetActorLocation();
    const double Distance = FVector::Dist2D(At, Target);
    if (Distance < Banks->LandmarkRadius() * 0.5)
        return Fail(FString::Printf(TEXT("the horse reached %.0f cm from the landmark's centre: the boulder did not block"), Distance));
    Self.RequestGait(EHorseGait::Trot);
    // Enter along the cleared trail. A straight line from a random start can hit
    // a trunk or slab before the sweep ever reaches the landmark.
    const auto* Stream = GetWorld()->GetSubsystem<UStreamFordFeature>();
    if (!Stream || !Stream->IsReady())
        return Fail(TEXT("the stream disappeared on approach to the boulder"));
    const stream::Ground& G = *Stream->GetStream();
    const FVector Ford(G.fordX(), G.fordY(), 0), Across(G.acrossX(), G.acrossY(), 0);
    const FVector Near = Ford - Across * G.design().routeOffset();
    const FVector Route[] = {Near - FVector(G.downX(), G.downY(), 0) * 1800, Near, Ford + Across * 270};
    if (Approach < int32(UE_ARRAY_COUNT(Route)) && FVector::Dist2D(At, Route[Approach]) < 65)
        ++Approach;
    const FVector Goal = Approach < int32(UE_ARRAY_COUNT(Route)) ? Route[Approach] : Target;
    Self.AddMovementInput((Goal - At).GetSafeNormal2D());
    // RidingMovement sweeps the chest ahead of the upright capsule. Check
    // that same box at contact, then require the actual landmark sphere.
    const FVector ChestExtent(horse::headOnReach(), horse::kBody[0].ey, horse::kBody[0].ez);
    const bool bAgainst = Distance < Banks->LandmarkRadius() + ChestExtent.Size2D() + 5;
    StillSeconds = bAgainst && Self.GetVelocity().Size2D() < 60 ? StillSeconds + DeltaTime : 0;
    if (StillSeconds >= 1)
    {
        // Corrections could hold a client that lacks the boulder, so this client must find it too.
        FCollisionQueryParams Query(TEXT("StreamBanksProbe"), true, &Self);
        FHitResult Hit;
        const FVector Chest = At + FVector(0, 0, 46);
        const FVector To = Chest + (Target - At).GetSafeNormal2D() * 15;
        const bool bHit = GetWorld()->SweepSingleByChannel(Hit, Chest, To, Self.GetActorQuat(), ECC_Pawn,
                                                          FCollisionShape::MakeBox(ChestExtent), Query);
        if (!bHit || Hit.GetActor() != Banks || !Hit.GetComponent() ||
            FVector::Dist2D(Hit.GetComponent()->GetComponentLocation(), Target) > 1)
            return Fail(FString::Printf(TEXT("stopped by the landmark, but this client's sweep toward it hit %s"),
                                        bHit && Hit.GetActor() ? *Hit.GetActor()->GetName() : TEXT("nothing")));
        if (bPeerMatched)
            return Pass(FString::Printf(TEXT("bank solids match the server's; the landmark boulder stopped the horse %.0f cm from its centre"), Distance));
    }
    if (Elapsed > StreamBanksProbeTimeout)
        Fail(FString::Printf(TEXT("%.0f cm from the landmark at %s on leg %d after %.0f s, %s"), Distance, *At.ToCompactString(), Approach, Elapsed, bPeerMatched ? TEXT("not stopped") : TEXT("peer digest unmatched")));
}
