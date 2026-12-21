#include "Features/BiomeRecipes/BiomeRecipesProbe.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/BiomeRecipes/BiomeProbeRoute.h"
#include "Features/BiomeRecipes/BiomeRecipesActor.h"
#include "Features/GenerationField/GenerationField.h"
#include "GameFramework/PlayerState.h"
#include "Pasture.h"

namespace
{
AHorseRunner* BiomeProbePeer(UWorld* World, const AHorseRunner& Self)
{
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (*It != &Self)
            return *It;
    return nullptr;
}

constexpr double BiomeProbeLane = biomeprobe::kLane;
} // namespace

void UBiomeRecipesProbe::Track(const ABiomeRecipes& Biome, const AHorseRunner& Horse, double PathV)
{
    const genfield::Layout& Layout = AGenerationField::Find(GetWorld())->Definition().layout;
    const FVector At = Horse.GetActorLocation();
    const double U = At.X - Layout.originX, V = At.Y - Layout.originY;
    if (FMath::Abs(V - PathV) > 250)
        return; // Only the ride along the path counts.
    const BiomeRecipesArt::FDefinition D = Biome.Definition();
    bBefore |= U < D.BlendFrom;
    bAfter |= U > D.BlendTo;
    if (U > D.BlendFrom + 100 && U < D.BlendTo - 100)
    {
        SlowestInBlend = FMath::Min(SlowestInBlend, double(Horse.GetVelocity().Size2D()));
        ++BlendSamples;
    }
}

void UBiomeRecipesProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    auto* Field = AGenerationField::Find(GetWorld());
    auto* Biome = ABiomeRecipes::Find(GetWorld());
    auto* Peer = BiomeProbePeer(GetWorld(), Self);
    if (!Field || !Field->IsBuilt() || !Biome || !Biome->IsBuilt() || !Peer)
    {
        if (Elapsed > 20)
            Fail(TEXT("the field or biome never appeared; enable GenerationField and BiomeRecipes on every process"));
        return;
    }
    if (Biome->AuthorityDigest() == 0)
        return; // The server's digest has not replicated yet.
    if (Biome->AuthorityDigest() != Biome->SolidDigest())
        return Fail(FString::Printf(TEXT("solids differ from the server: digest %016llx here, %016llx there"),
                                    (unsigned long long)Biome->SolidDigest(), (unsigned long long)Biome->AuthorityDigest()));
    const genfield::Layout& Layout = Field->Definition().layout;
    const double Width = Layout.patchesX * Layout.patchSize;
    const double U = Self.GetActorLocation().X - Layout.originX, V = Self.GetActorLocation().Y - Layout.originY;
    const double PathV = genfield::detail::pathCentre(Layout, FMath::Clamp(U, 0.0, Width));
    if (Role < 0)
    {
        const APlayerState* Mine = Self.GetPlayerState();
        const APlayerState* Theirs = Peer->GetPlayerState();
        if (!Mine || !Theirs)
            return;
        Role = Mine->GetPlayerId() < Theirs->GetPlayerId() ? 0 : 1;
        Self.RequestGait(EHorseGait::Gallop);
        UE_LOG(LogTemp, Display, TEXT("BiomeRecipesProbe: role %d from field (%.0f, %.0f), %d solids, digest %016llx"), Role, U, V,
               Biome->SolidCount(), (unsigned long long)Biome->SolidDigest());
    }
    Track(*Biome, Self, PathV);
    FVector Want = FVector::ZeroVector;
    if (Role == 0)
    {
        // Out along the path to the far end.
        if (U < Width - 150)
            Want = FVector(250, PathV - BiomeProbeLane - V, 0);
        else
            bDone = true;
    }
    else
    {
        // South of the field to beyond its far end, back onto the path's line, then home along it
        // (BiomeProbeRoute.h, checked natively by Tools/check BiomeRecipes/route).
        const auto Legs = biomeprobe::homeward(Layout);
        while (Leg < int32(Legs.size()) && Legs[size_t(Leg)].reached({U, V}))
            ++Leg;
        bDone = Leg >= int32(Legs.size());
        const probe::Point Aim = biomeprobe::aim(Layout, FMath::Min(Leg, int32(Legs.size()) - 1), U);
        const FVector2D Target(Aim.x, Aim.y);
        Want = FVector(Target.X - U, Target.Y - V, 0);
    }
    if (!bDone)
    {
        Self.AddMovementInput(Want.GetSafeNormal());
        if (Elapsed > 60)
            Fail(FString::Printf(TEXT("role %d still on leg %d at field (%.0f, %.0f) after %.0f s"), Role, Leg, U, V, Elapsed));
        return;
    }
    if (!Crossed())
        return Fail(TEXT("finished without crossing the whole transect along the path"));
    if (BlendSamples < 5)
        return Fail(FString::Printf(TEXT("only %d speed samples inside the blend; the speed check needs at least 5"), BlendSamples));
    if (SlowestInBlend < 0.6 * AHorseRunner::GaitSpeed(EHorseGait::Gallop))
        return Fail(FString::Printf(TEXT("slowed to %.0f cm/s inside the blend"), SlowestInBlend));
    const auto* Watcher = Peer->FindComponentByClass<UBiomeRecipesProbe>();
    if (Watcher && Watcher->Crossed())
        Pass(FString::Printf(TEXT("crossed the %s %s at a gallop (slowest %.0f cm/s over %d samples), watched the peer cross the other way; %d solids match the server (%016llx)"),
                             Biome->Definition().To == BiomeRecipesArt::NoPreset ? TEXT("single-preset stretch") : TEXT("transect"),
                             Role == 0 ? TEXT("outward") : TEXT("homeward"), SlowestInBlend, BlendSamples, Biome->SolidCount(),
                             (unsigned long long)Biome->SolidDigest()));
    else if (Elapsed > 60)
        Fail(TEXT("the peer never crossed the transect"));
}

void UBiomeRecipesProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    const auto* Field = AGenerationField::Find(GetWorld());
    if (const auto* Biome = ABiomeRecipes::Find(GetWorld()); Field && Field->IsBuilt() && Biome && Biome->IsBuilt())
    {
        const genfield::Layout& Layout = Field->Definition().layout;
        const double U = Peer.GetActorLocation().X - Layout.originX;
        Track(*Biome, Peer, genfield::detail::pathCentre(Layout, FMath::Clamp(U, 0.0, Layout.patchesX * Layout.patchSize)));
    }
}
