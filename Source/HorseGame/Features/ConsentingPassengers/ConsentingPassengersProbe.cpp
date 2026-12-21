#include "Features/ConsentingPassengers/ConsentingPassengersProbe.h"
#include "Features/ConsentingPassengers/ConsentingPassengers.h"
#include "Features/PaddockField/PaddockField.h"
#include "Components/CapsuleComponent.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

void UConsentingPassengersProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UConsentingPassengersProbe, Role);
    DOREPLIFETIME(UConsentingPassengersProbe, Start);
}

void UConsentingPassengersProbe::Ready_Implementation()
{
    bServerReady = true;
    TArray<AHorseRunner*> Horses;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
    {
        auto* Probe = It->FindComponentByClass<UConsentingPassengersProbe>();
        if (!Probe || !Probe->bServerReady || Probe->Start || !It->GetPlayerState()) return;
        Horses.Add(*It);
    }
    if (Horses.Num() != 2) return;
    Horses.Sort([](const AHorseRunner& A, const AHorseRunner& B)
    { return A.GetPlayerState()->GetPlayerId() < B.GetPlayerState()->GetPlayerId(); });
    const float When = GetWorld()->GetGameState()->GetServerWorldTimeSeconds() + 4.f;
    for (int32 I = 0; I < Horses.Num(); ++I)
    {
        AHorseRunner& Horse = *Horses[I];
        const double X = -3000., Y = 1000. + I * 240.;
        const FVector Position(X, Y, UPaddockFieldFeature::GroundZ(*GetWorld(), X, Y) + Horse.GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 4.);
        Horse.GetCharacterMovement()->StopMovementImmediately();
        Horse.SetActorLocation(Position, false, nullptr, ETeleportType::TeleportPhysics);
        auto* Probe = Horse.FindComponentByClass<UConsentingPassengersProbe>();
        Probe->Role = uint8(I);
        Probe->Start = When;
        Horse.ForceNetUpdate();
    }
}

void UConsentingPassengersProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    if (!bRequestedReady) { bRequestedReady = true; Ready(); }
    if (Elapsed > 30) return Fail(TEXT("passenger probe timed out"));
    auto* Mine = Self.FindComponentByClass<UConsentingPassengersComponent>();
    AHorseRunner* Peer = nullptr;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        if (*It != &Self) { Peer = *It; break; }
    auto* Other = Peer ? Peer->FindComponentByClass<UConsentingPassengersComponent>() : nullptr;
    auto* State = GetWorld()->GetGameState();
    if (!Mine || !Other || !State || !Start || Role > 1) return;
    const float T = State->GetServerWorldTimeSeconds() - Start;
    if (T < 0) return;
    auto* Rider = Role == 1 ? Mine : Other;
    auto* Host = Role == 0 ? Mine : Other;
    AHorseRunner* HostHorse = Role == 0 ? &Self : Peer;
    switch (Phase)
    {
    case 0: if (Role == 1) Mine->ToggleJoin(); ++Phase; break;
    case 1:
        if (T < 2) break;
        if (Rider->CarrierHorse()) return Fail(TEXT("uninvited mount accepted"));
        if (Role == 0) Mine->ToggleOffer();
        ++Phase; break;
    case 2:
        if (T < 4) break;
        if (!Host->IsOffering()) return Fail(TEXT("offer did not replicate"));
        if (Role == 1) Mine->ToggleJoin();
        ++Phase; break;
    case 3:
        if (T < 7) break;
        if (Rider->CarrierHorse() != HostHorse) return Fail(TEXT("offered mount did not replicate"));
        if (Role == 1) Mine->GetFree();
        ++Phase; break;
    case 4:
        if (T < 9) break;
        if (Rider->CarrierHorse() || Host->IsOffering()) return Fail(TEXT("release did not withdraw the ride"));
        if (Role == 1) Mine->ToggleJoin();
        ++Phase; break;
    case 5:
        if (T < 11) break;
        if (Rider->CarrierHorse()) return Fail(TEXT("re-entry without another offer accepted"));
        Pass(TEXT("offer, rejected join, mount, release and refusal replicated"));
        ++Phase; break;
    default: break;
    }
}
