#include "Features/MudHoofprints/MudReplicationProbe.h"
#include "Features/MudHoofprints/MudHoofprints.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

void UMudReplicationProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UMudReplicationProbe, bAcknowledged);
}

void UMudReplicationProbe::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    // The first rider is stained before the probe's Drive waits for a peer.
    // A late-joining client should receive that state, with no splash RPC.
    if (!bSeeded && GetOwner()->HasAuthority())
        if (auto* Coat = GetOwner()->FindComponentByClass<UMudCoat>())
        {
            Coat->Stain();
            bSeeded = true;
        }
}

void UMudReplicationProbe::ServerAcknowledge_Implementation()
{
    if (!bSeeded || bAcknowledged) return;
    const auto* Coat = GetOwner()->FindComponentByClass<UMudCoat>();
    if (!Coat || !Coat->IsStained()) return;
    bAcknowledged = true;
    GetOwner()->ForceNetUpdate();
    int32 Riders = 0;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
    {
        if (!It->IsPlayerControlled()) continue;
        ++Riders;
        const auto* Probe = It->FindComponentByClass<UMudReplicationProbe>();
        if (!Probe || !Probe->bAcknowledged) return;
    }
    if (Riders >= 2) UMudHoofprintsFeature::ResetField(*GetWorld());
}

void UMudReplicationProbe::Drive(AHorseRunner& Self, float Delta)
{
    if (Elapsed > 25) return Fail(TEXT("Mud replication/reset probe timed out"));
    auto* OwnCoat = Self.FindComponentByClass<UMudCoat>();
    if (!OwnCoat) return;
    bool bPeerStained = false, bPeerClean = false;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
    {
        if (*It == &Self) continue;
        if (const auto* Coat = It->FindComponentByClass<UMudCoat>())
        {
            bPeerStained |= Coat->IsStained();
            bPeerClean |= !Coat->IsStained();
        }
    }
    if (!bSent && OwnCoat->IsStained() && bPeerStained)
    {
        bSawPeer = bSent = true;
        ServerAcknowledge();
    }
    if (bSawPeer && bAcknowledged && !OwnCoat->IsStained() && bPeerClean)
        Pass(TEXT("persistent peer stain replicated and field reset cleared both coats"));
}
