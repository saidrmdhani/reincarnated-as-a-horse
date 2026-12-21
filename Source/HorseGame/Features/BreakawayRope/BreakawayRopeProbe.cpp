#include "Features/BreakawayRope/BreakawayRopeProbe.h"
#include "Features/BreakawayRope/BreakawayRope.h"
#include "Features/PaddockToys/PaddockToys.h"
#include "Features/PaddockField/PaddockField.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

void UBreakawayRopeProbe::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    const auto* State = GetWorld()->GetGameState();
    if (GetNetMode() == NM_ListenServer && Horse && Horse->IsLocallyControlled() && State && State->PlayerArray.Num() >= 2)
    {
        Drive(*Horse, Delta);
        Elapsed += Delta;
    }
}

void UBreakawayRopeProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UBreakawayRopeProbe, Role);
    DOREPLIFETIME(UBreakawayRopeProbe, Start);
    DOREPLIFETIME(UBreakawayRopeProbe, bRejected);
    DOREPLIFETIME(UBreakawayRopeProbe, bReset);
}
void UBreakawayRopeProbe::Ready_Implementation()
{
    bReadySent = true;
    TArray<AHorseRunner*> Horses;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
    {
        const auto* Probe = It->FindComponentByClass<UBreakawayRopeProbe>();
        if (!Probe || !Probe->bReadySent || !It->GetPlayerState()) return;
        Horses.Add(*It);
    }
    if (Horses.Num() != 2) return;
    Horses.Sort([](const AHorseRunner& A, const AHorseRunner& B) { return A.GetPlayerState()->GetPlayerId() < B.GetPlayerState()->GetPlayerId(); });
    for (TActorIterator<APaddockToy> It(GetWorld()); It; ++It) return; // run with PaddockToys disabled
    for (int32 I = 0; I < 2; ++I)
    {
        auto* Probe = Horses[I]->FindComponentByClass<UBreakawayRopeProbe>();
        if (Probe->Start) return;
        Horses[I]->GetCharacterMovement()->StopMovementImmediately();
        const double X = 1800, Y = I * 240.;
        const double Z = UPaddockFieldFeature::GroundZ(*GetWorld(), X, Y) + Horses[I]->GetSimpleCollisionHalfHeight() + 5.;
        Horses[I]->SetActorLocation(FVector(X, Y, Z), false, nullptr, ETeleportType::TeleportPhysics);
        Probe->Role = uint8(I);
        Probe->Start = GetWorld()->GetTimeSeconds() + 3.;
        Horses[I]->ForceNetUpdate();
    }
}
void UBreakawayRopeProbe::CheckRejection_Implementation()
{
    auto* Rope = GetOwner()->FindComponentByClass<UBreakawayRopeComponent>();
    if (Role != 0 || !Rope || !Rope->HasPending()) return;
    for (TActorIterator<ABreakawayRope> It(GetWorld()); It; ++It) return;
    bRejected = true;
    GetOwner()->ForceNetUpdate();
}
void UBreakawayRopeProbe::ResetField_Implementation()
{
    if (Role != 0) return;
    bool bFound = false;
    for (TActorIterator<ABreakawayRope> It(GetWorld()); It; ++It) bFound = true;
    if (!bFound) return;
    UBreakawayRopeFeature::ReleaseAll(*GetWorld());
    bReset = true;
    GetOwner()->ForceNetUpdate();
}
void UBreakawayRopeProbe::Drive(AHorseRunner& Self, float Delta)
{
    if (Elapsed > 25) return Fail(TEXT("rope consent, release or reset timed out"));
    if (!bReadySent) { bReadySent = true; Ready(); }
    if (Role > 1 || !Start || !GetWorld()->GetGameState()) return;
    auto* Rope = Self.FindComponentByClass<UBreakawayRopeComponent>();
    if (!Rope) return;
    UBreakawayRopeProbe* Maker = Role == 0 ? this : nullptr;
    UBreakawayRopeComponent* Partner = nullptr;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
    {
        if (auto* Other = It->FindComponentByClass<UBreakawayRopeProbe>(); Other && Other->Role == 0) Maker = Other;
        if (*It != &Self) Partner = It->FindComponentByClass<UBreakawayRopeComponent>();
    }
    if (!Maker) return;
    const double Time = GetWorld()->GetGameState()->GetServerWorldTimeSeconds() - Start;
    bool bRope = false;
    for (TActorIterator<ABreakawayRope> It(GetWorld()); It; ++It) bRope = true;
    if (Role == 0 && Time > .2 && !bSelf) { bSelf = true; Rope->SelectSelf(); }
    if (Role == 0 && Time > .8 && !bDeniedAttempt) { bDeniedAttempt = true; Rope->SelectNearest(); }
    if (Role == 0 && Time > 1.5 && !bCheckSent) { bCheckSent = true; CheckRejection(); }
    if (Role == 1 && Time > 2.5 && Maker->bRejected && !bOffer) { bOffer = true; Rope->ToggleConsent(); }
    if (Role == 0 && Time > 3.5 && bRejected && Partner && Partner->IsOffering() && !bConnect) { bConnect = true; Rope->SelectNearest(); }
    if (Time > 3.5 && bRope) bSawFirst = true;
    if (Role == 1 && Time > 5 && bSawFirst && !bRelease) { bRelease = true; Rope->Release(); }
    if (Time > 5 && bSawFirst && !bRope) bSawRelease = true;
    if (Role == 1 && Time > 6 && bSawRelease && !bOfferAgain) { bOfferAgain = true; Rope->ToggleConsent(); }
    if (Role == 0 && Time > 6 && bSawRelease && !bSelfAgain) { bSelfAgain = true; Rope->SelectSelf(); }
    if (Role == 0 && Time > 7 && bSelfAgain && Partner && Partner->IsOffering() && !bConnectAgain) { bConnectAgain = true; Rope->SelectNearest(); }
    if (Time > 7 && bSawRelease && bRope) bSawSecond = true;
    if (Role == 0 && Time > 8.5 && bSawSecond && !bResetSent) { bResetSent = true; ResetField(); }
    if (Time > 9 && Maker->bReset && bRejected == (Role == 0) && bSawSecond && !bRope && !Rope->IsOffering())
        Pass(TEXT("uninvited join rejected; both clients saw consent, release, reconnection and reset"));
}
