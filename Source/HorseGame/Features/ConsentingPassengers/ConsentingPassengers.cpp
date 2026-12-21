#include "Features/ConsentingPassengers/ConsentingPassengers.h"
#include "Features/ConsentingPassengers/PassengerRules.h"
#include "Features/PaddockField/PaddockField.h"
#include "Features/PaddockMouth/PaddockMouth.h"
#include "Components/CapsuleComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Net/UnrealNetwork.h"
#include "Misc/App.h"
#include "Pasture.h"

namespace
{
UConsentingPassengersComponent* PassengerComponent(AHorseRunner* Horse)
{
    return IsValid(Horse) ? Horse->FindComponentByClass<UConsentingPassengersComponent>() : nullptr;
}
}

void UConsentingPassengersFeature::HorseReady(AHorseRunner& Horse)
{
    if (Horse.HasAuthority() && APastureState::UsesBuiltInArena(GetWorld()->GetMapName()))
        AddReplicatedComponent<UConsentingPassengersComponent>(Horse);
}

UConsentingPassengersComponent::UConsentingPassengersComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    SetIsReplicatedByDefault(true);
}

void UConsentingPassengersComponent::BeginPlay()
{
    Super::BeginPlay();
    if (!FApp::CanEverRender() || GetNetMode() == NM_DedicatedServer) return;
    OfferMarker = NewObject<UTextRenderComponent>(GetOwner());
    OfferMarker->SetupAttachment(GetOwner()->GetRootComponent());
    OfferMarker->SetRelativeLocation(FVector(0, 0, 250));
    OfferMarker->SetHorizontalAlignment(EHTA_Center);
    OfferMarker->SetWorldSize(28);
    OfferMarker->SetTextRenderColor(FColor(255, 220, 142));
    OfferMarker->SetText(FText::FromString(TEXT("RIDE OFFER")));
    OfferMarker->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    OfferMarker->RegisterComponent();
    OnRep_Offer();
}

void UConsentingPassengersComponent::OnRep_Offer()
{
    if (OfferMarker) OfferMarker->SetVisibility(bOffering);
}

void UConsentingPassengersComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UConsentingPassengersComponent, Carrier);
    DOREPLIFETIME(UConsentingPassengersComponent, Passenger);
    DOREPLIFETIME(UConsentingPassengersComponent, bOffering);
    DOREPLIFETIME(UConsentingPassengersComponent, bPendingLanding);
}

void UConsentingPassengersComponent::ToggleOffer()
{
    ServerOffer(Paddock::Epoch(*CastChecked<AHorseRunner>(GetOwner())));
}

void UConsentingPassengersComponent::ToggleJoin()
{
    ServerJoin(Paddock::Epoch(*CastChecked<AHorseRunner>(GetOwner())));
}

void UConsentingPassengersComponent::GetFree() { ServerFree(); }

int UConsentingPassengersComponent::Depth() const
{
    int Count = 1;
    const UConsentingPassengersComponent* Node = this;
    while (Node && Node->Carrier && Count <= PassengerRules::MaxHorses)
    {
        Node = PassengerComponent(Node->Carrier);
        ++Count;
    }
    return Count;
}

int UConsentingPassengersComponent::Height() const
{
    int Count = 1;
    const UConsentingPassengersComponent* Node = this;
    while (Node && Node->Passenger && Count <= PassengerRules::MaxHorses)
    {
        Node = PassengerComponent(Node->Passenger);
        ++Count;
    }
    return Count;
}

void UConsentingPassengersComponent::ServerOffer_Implementation(uint32 Epoch)
{
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    if (Epoch != Paddock::Epoch(Horse)) return;
    if (bOffering) { bOffering = false; OnRep_Offer(); Horse.ForceNetUpdate(); return; }
    if (!Horse.IsPlayerControlled() || Paddock::Down(Horse) || bPendingLanding || Passenger ||
        (!bServerMounted && Horse.GetCharacterMovement()->IsFalling()) || Depth() >= PassengerRules::MaxHorses)
        return;
    bOffering = true;
    OnRep_Offer();
    OfferEpoch = Epoch;
    Horse.ForceNetUpdate();
}

void UConsentingPassengersComponent::ServerJoin_Implementation(uint32 Epoch)
{
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    if (Epoch != Paddock::Epoch(Horse)) return;
    if (bServerMounted) { Leave(); return; }
    if (!Horse.IsPlayerControlled() || Paddock::Down(Horse) || bPendingLanding || Horse.GetCharacterMovement()->IsFalling() ||
        GetWorld()->GetTimeSeconds() < NextJoin) return;
    // Joining while carrying another horse would move a whole stack without the upper rider's consent.
    if (Passenger) return;
    UConsentingPassengersComponent* Best = nullptr;
    double Nearest = PassengerRules::JoinDistance;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
    {
        auto* Other = PassengerComponent(*It);
        const double Distance = Horse.GetDistanceTo(*It);
        if (!Other || !It->IsPlayerControlled() || Paddock::Down(**It) || Other->bPendingLanding ||
            (!Other->bServerMounted && It->GetCharacterMovement()->IsFalling()) || Other->OfferEpoch != Paddock::Epoch(**It) ||
            !PassengerRules::CanJoin(Other->bOffering, Other->Passenger != nullptr, *It == &Horse,
                                    Carrier != nullptr, false, Other->Depth(), Height(), Distance) || Distance > Nearest)
            continue;
        FCollisionQueryParams Query(SCENE_QUERY_STAT(PassengerJoin), false, &Horse);
        Query.AddIgnoredActor(*It);
        if (GetWorld()->LineTraceTestByChannel(Horse.GetActorLocation(), It->GetActorLocation(), ECC_Pawn, Query))
            continue;
        if (Other->Carrier) Query.AddIgnoredActor(Other->Carrier);
        const FVector Seat = It->GetActorLocation() + FVector(0, 0, 185.);
        if (GetWorld()->OverlapBlockingTestByChannel(Seat, It->GetActorQuat(), ECC_Pawn,
                                                      Horse.GetCapsuleComponent()->GetCollisionShape(), Query))
            continue;
        Best = Other;
        Nearest = Distance;
    }
    if (!Best) return;
    auto* Host = CastChecked<AHorseRunner>(Best->GetOwner());
    Best->bOffering = false;
    Best->OnRep_Offer();
    Best->Passenger = &Horse;
    bOffering = false;
    OnRep_Offer();
    Carrier = Host;
    bServerMounted = true;
    JoinedEpoch = Epoch;
    CarrierEpoch = Paddock::Epoch(*Host);
    LastCarrierLocation = Host->GetActorLocation();
    Paddock::Release(Horse);
    OnRep_Carrier();
    Host->ForceNetUpdate();
    Horse.ForceNetUpdate();
}

void UConsentingPassengersComponent::ServerFree_Implementation()
{
    ReleaseNow();
}

void UConsentingPassengersComponent::ReleaseNow(bool bNotifyLanding)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || bFindingLanding) return;
    bOffering = false;
    OnRep_Offer();
    if (auto* Upper = PassengerComponent(Passenger)) Upper->Leave(bNotifyLanding);
    if (bServerMounted) Leave(bNotifyLanding);
    NextJoin = FMath::Max(NextJoin, GetWorld()->GetTimeSeconds() + .8);
    GetOwner()->ForceNetUpdate();
}

void UConsentingPassengersComponent::OnRep_Carrier()
{
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    auto* Move = Horse.GetCharacterMovement();
    if (Carrier)
    {
        Horse.StopJumping();
        Move->StopMovementImmediately();
        Move->DisableMovement();
        Horse.SetActorEnableCollision(false);
    }
    else if (bPendingLanding)
    {
        Horse.SetActorEnableCollision(false);
        bLandingMove = true;
        Move->SetMovementMode(MOVE_Flying);
    }
    else
    {
        Horse.SetActorEnableCollision(true);
        if (!Paddock::Down(Horse) && (Move->MovementMode == MOVE_None || bLandingMove))
            Move->SetMovementMode(MOVE_Falling);
        bLandingMove = false;
    }
}

bool UConsentingPassengersComponent::Land(AHorseRunner& Horse)
{
    const auto* Capsule = Horse.GetCapsuleComponent();
    FCollisionQueryParams Query(SCENE_QUERY_STAT(PassengerLand), true, &Horse);
    // Search around the carrier, checking a stable floor and the upright capsule.
    const FVector Origin = IsValid(Carrier.Get()) ? Carrier->GetActorLocation() : Horse.GetActorLocation();
    for (int32 I = 0; I < 24; ++I)
    {
        const double Radius = I < 8 ? 180. : I < 16 ? 340. : 500.;
        const FVector Test = Origin + FRotator(0, (I % 8) * 45., 0).Vector() * Radius;
        FHitResult Floor;
        if (!GetWorld()->LineTraceSingleByChannel(Floor, Test + FVector(0, 0, 120), Test - FVector(0, 0, 1200), ECC_Pawn, Query) ||
            Floor.ImpactNormal.Z < .74 || !Floor.GetComponent() || Floor.GetComponent()->IsSimulatingPhysics()) continue;
        const FVector At = Floor.ImpactPoint + FVector(0, 0, Capsule->GetScaledCapsuleHalfHeight() + 4.);
        if (GetWorld()->OverlapBlockingTestByChannel(At, Horse.GetActorQuat(), ECC_Pawn, Capsule->GetCollisionShape(), Query)) continue;
        if (Horse.SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics)) return true;
    }
    TGuardValue<bool> LandingGuard(bFindingLanding, true);
    return UPaddockFieldFeature::Rescue(Horse);
}

void UConsentingPassengersComponent::Leave(bool bNotifyLanding)
{
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    if (!Horse.HasAuthority()) return;
    bOffering = false;
    OnRep_Offer();
    if (auto* Upper = PassengerComponent(Passenger)) Upper->Leave(bNotifyLanding);
    Passenger = nullptr;
    if (!bServerMounted) return;
    const bool bLanded = Land(Horse);
    if (auto* Host = PassengerComponent(Carrier))
    {
        if (Host->Passenger == &Horse) Host->Passenger = nullptr;
        Host->bOffering = false;
        Host->OnRep_Offer();
        Host->GetOwner()->ForceNetUpdate();
    }
    Carrier = nullptr;
    bServerMounted = false;
    bPendingLanding = !bLanded;
    NextLanding = GetWorld()->GetTimeSeconds() + .25;
    NextJoin = GetWorld()->GetTimeSeconds() + .8;
    OnRep_Carrier();
    Horse.GetCharacterMovement()->StopMovementImmediately();
    if (bLanded && bNotifyLanding) ClientLanded(Horse.GetActorLocation(), Horse.GetActorRotation().Yaw);
    Horse.ForceNetUpdate();
}

void UConsentingPassengersComponent::ClientLanded_Implementation(FVector_NetQuantize10 Location, float Yaw)
{
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    Horse.SetActorLocationAndRotation(Location, FRotator(0, Yaw, 0), false, nullptr, ETeleportType::TeleportPhysics);
}

void UConsentingPassengersComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    if (GetOwner() && GetOwner()->HasAuthority())
    {
        if (auto* Upper = PassengerComponent(Passenger)) Upper->Leave();
        if (bServerMounted) Leave();
    }
    Super::EndPlay(Reason);
}

void UConsentingPassengersComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    if (Horse.HasAuthority())
    {
        if (bOffering && (!Horse.IsPlayerControlled() || Paddock::Down(Horse) || bPendingLanding || Passenger ||
            (!bServerMounted && Horse.GetCharacterMovement()->IsFalling()) || OfferEpoch != Paddock::Epoch(Horse)))
        { bOffering = false; OnRep_Offer(); Horse.ForceNetUpdate(); }
        if (bPendingLanding && GetWorld()->GetTimeSeconds() >= NextLanding)
        {
            NextLanding = GetWorld()->GetTimeSeconds() + .25;
            if (Land(Horse))
            {
                bPendingLanding = false;
                OnRep_Carrier();
                ClientLanded(Horse.GetActorLocation(), Horse.GetActorRotation().Yaw);
                Horse.ForceNetUpdate();
            }
        }
        if (!bServerMounted) return;
        AHorseRunner* Host = Carrier.Get();
        auto* HostState = PassengerComponent(Host);
        if (!IsValid(Host) || !Host->IsPlayerControlled() || !Horse.IsPlayerControlled() || !HostState || HostState->Passenger != &Horse ||
            Paddock::Down(Horse) || Paddock::Down(*Host) || JoinedEpoch != Paddock::Epoch(Horse) || CarrierEpoch != Paddock::Epoch(*Host) ||
            FVector::DistSquared(Host->GetActorLocation(), LastCarrierLocation) > FMath::Square(600.))
        { Leave(); return; }
        LastCarrierLocation = Host->GetActorLocation();
        const FVector Position = Host->GetActorLocation() + FVector(0, 0, 185.);
        FCollisionQueryParams Query(SCENE_QUERY_STAT(PassengerClearance), false, &Horse);
        Query.AddIgnoredActor(Host);
        if (auto* Base = PassengerComponent(Host); Base && Base->Carrier) Query.AddIgnoredActor(Base->Carrier);
        if (Passenger) Query.AddIgnoredActor(Passenger);
        // Check obstacles even though mounted horses cannot obstruct the carrier.
        if (GetWorld()->OverlapBlockingTestByChannel(Position, Host->GetActorQuat(), ECC_Pawn,
                                                       Horse.GetCapsuleComponent()->GetCollisionShape(), Query))
        { Leave(); return; }
        Horse.SetActorLocationAndRotation(Position, FRotator(0, Host->GetActorRotation().Yaw, 0), false, nullptr, ETeleportType::TeleportPhysics);
    }
    else if (Horse.IsLocallyControlled() && IsValid(Carrier.Get()))
    {
        const FVector Position = Carrier->GetActorLocation() + FVector(0, 0, 185.);
        Horse.SetActorLocationAndRotation(Position, FRotator(0, Carrier->GetActorRotation().Yaw, 0));
    }
}
