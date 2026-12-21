#include "Features/BreakawayRope/BreakawayRope.h"
#include "Features/BreakawayRope/RopeRules.h"
#include "Features/PaddockMouth/PaddockMouth.h"
#include "Features/PaddockToys/PaddockToys.h"
#include "Features/PaddockField/PaddockField.h"
#include "Foundation/LowPoly.h"
#include "Foundation/LowPolyMesh.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/App.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "ProceduralMeshComponent.h"

namespace
{
bool Eligible(AActor* Actor, int32 Slot, AHorseRunner* Maker)
{
    if (!IsValid(Actor)) return false;
    if (auto* Toy = Cast<APaddockToy>(Actor))
        return Slot >= 0 && Slot < Toy->GripCount() && !IsValid(Toy->Holder(Slot));
    if (auto* Horse = Cast<AHorseRunner>(Actor))
    {
        auto* Consent = Horse->FindComponentByClass<UBreakawayRopeComponent>();
        return Slot == 0 && Horse->IsPlayerControlled() && !Paddock::Down(*Horse) && Consent && (Horse == Maker || Consent->IsOffering());
    }
    return false;
}
FVector Endpoint(AActor* Actor, int32 Slot)
{
    if (auto* Toy = Cast<APaddockToy>(Actor)) return Toy->GripPoint(Slot);
    return Actor->GetActorLocation() + FVector(0,0,35);
}
}

UBreakawayRopeComponent::UBreakawayRopeComponent()
{
    SetIsReplicatedByDefault(true);
    PrimaryComponentTick.bCanEverTick = true;
}
void UBreakawayRopeComponent::BeginPlay()
{
    Super::BeginPlay();
    ObservedEpoch = Paddock::Epoch(*CastChecked<AHorseRunner>(GetOwner()));
}
void UBreakawayRopeComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UBreakawayRopeComponent, bOffering);
    DOREPLIFETIME_CONDITION(UBreakawayRopeComponent, Pending, COND_OwnerOnly);
}
void UBreakawayRopeComponent::SelectSelf() { ServerSelect(true, Paddock::Epoch(*CastChecked<AHorseRunner>(GetOwner()))); }
void UBreakawayRopeComponent::SelectNearest() { ServerSelect(false, Paddock::Epoch(*CastChecked<AHorseRunner>(GetOwner()))); }
void UBreakawayRopeComponent::ToggleConsent() { ServerConsent(Paddock::Epoch(*CastChecked<AHorseRunner>(GetOwner()))); }
void UBreakawayRopeComponent::Release() { ServerRelease(); }
FString UBreakawayRopeComponent::Feedback() const
{
    return GetWorld() && GetWorld()->GetTimeSeconds() < FeedbackUntil ? LastFeedback : FString();
}
void UBreakawayRopeComponent::ClientFeedback_Implementation(const FString& Message)
{
    LastFeedback = Message;
    FeedbackUntil = GetWorld()->GetTimeSeconds() + 2.5;
}
void UBreakawayRopeComponent::SyncEpoch(uint32 Epoch)
{
    if (Epoch != ObservedEpoch)
    {
        ObservedEpoch = Epoch;
        ReleaseNow();
    }
}
void UBreakawayRopeComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    if (GetOwner()->HasAuthority())
    {
        const uint32 Current = Paddock::Epoch(*CastChecked<AHorseRunner>(GetOwner()));
        SyncEpoch(Current);
        auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
        if (bOffering && (!Horse.IsPlayerControlled() || Paddock::Down(Horse))) ReleaseNow();
    }
    if (GetOwner()->HasAuthority() && Pending &&
        (GetWorld()->GetTimeSeconds() > PendingUntil || PendingEpoch != Paddock::Epoch(*CastChecked<AHorseRunner>(GetOwner()))))
    {
        Pending = nullptr;
        PendingSlot = INDEX_NONE;
        GetOwner()->ForceNetUpdate();
    }
}
void UBreakawayRopeComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    if (GetOwner()->HasAuthority()) ReleaseNow();
    Super::EndPlay(Reason);
}
void UBreakawayRopeComponent::ServerConsent_Implementation(uint32 Epoch)
{
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    if (Epoch != Paddock::Epoch(Horse) || !Horse.IsPlayerControlled() || Paddock::Down(Horse)) return;
    SyncEpoch(Epoch);
    bOffering = !bOffering;
    if (!bOffering) ReleaseNow();
    ClientFeedback(bOffering ? TEXT("Rope offer open.") : TEXT("Rope offer withdrawn."));
    GetOwner()->ForceNetUpdate();
}
void UBreakawayRopeComponent::ServerRelease_Implementation() { ReleaseNow(); }
void UBreakawayRopeComponent::ReleaseNow()
{
    if (!GetOwner() || !GetOwner()->HasAuthority()) return;
    bOffering = false;
    GetOwner()->ForceNetUpdate();
    Pending = nullptr;
    PendingSlot = INDEX_NONE;
    if (auto* Horse = Cast<AHorseRunner>(GetOwner()))
    {
        // A rider holding a different grip on a tethered cart or prop can
        // release that end using the same get-free action as a horse endpoint.
        if (auto* Mouth = Horse->FindComponentByClass<UPaddockMouth>())
            if (auto* Held = Mouth->Held()) UBreakawayRopeFeature::ReleaseFor(*Held);
        for (TActorIterator<ABreakawayRope> It(GetWorld()); It; ++It)
            if (It->Involves(*Horse)) It->Destroy();
    }
}
void UBreakawayRopeComponent::ServerSelect_Implementation(bool bSelf, uint32 Epoch)
{
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    if (!Horse || Epoch != Paddock::Epoch(*Horse) || !Horse->IsPlayerControlled() || Paddock::Down(*Horse)) return;
    SyncEpoch(Epoch);
    // Exactly one rope in this experiment; this also rules out networks and loops.
    for (TActorIterator<ABreakawayRope> It(GetWorld()); It; ++It)
    {
        ClientFeedback(TEXT("The field already has a rope."));
        return;
    }
    if (IsValid(Pending) && (GetWorld()->GetTimeSeconds() > PendingUntil || PendingEpoch != Paddock::Epoch(*Horse)))
        Pending = nullptr;
    AActor* Candidate = bSelf ? Horse : nullptr;
    int32 Slot = 0;
    double Best = FMath::Square(BreakawayRope::MaxAttachDistance);
    if (!bSelf)
    {
        auto Consider = [&](AActor* Actor, int32 Index)
        {
            if (Actor == Pending || !Eligible(Actor, Index, Horse)) return;
            const FVector At = Endpoint(Actor, Index);
            const double Distance = FVector::DistSquared(Horse->GetActorLocation(), At);
            if (Distance >= Best) return;
            FCollisionQueryParams Query(SCENE_QUERY_STAT(RopeSelect), false, Horse);
            Query.AddIgnoredActor(Actor);
            if (GetWorld()->LineTraceTestByChannel(Horse->GetActorLocation(), At, ECC_Pawn, Query)) return;
            Candidate = Actor; Slot = Index; Best = Distance;
        };
        for (TActorIterator<APaddockToy> It(GetWorld()); It; ++It)
            for (int32 Index = 0; Index < It->GripCount(); ++Index) Consider(*It, Index);
        for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
            if (*It != Horse) Consider(*It, 0);
    }
    if (!Candidate || !Eligible(Candidate, Slot, Horse))
    {
        ClientFeedback(TEXT("No free, willing rope end nearby."));
        return;
    }
    if (!IsValid(Pending))
    {
        Pending = Candidate; PendingSlot = Slot; PendingEpoch = Paddock::Epoch(*Horse);
        PendingUntil = GetWorld()->GetTimeSeconds() + 12.;
        Horse->ForceNetUpdate();
        ClientFeedback(TEXT("First rope end selected."));
        return;
    }
    AActor* First = Pending.Get();
    const int32 FirstSlot = PendingSlot;
    Pending = nullptr; PendingSlot = INDEX_NONE;
    // Reject same actor even at different grips: a single object is not a tether.
    const double Distance = FVector::Dist(Endpoint(First, FirstSlot), Endpoint(Candidate, Slot));
    if (!BreakawayRope::CanJoin(Eligible(First, FirstSlot, Horse), Eligible(Candidate, Slot, Horse), First == Candidate, true, Distance))
    {
        Horse->ForceNetUpdate();
        ClientFeedback(TEXT("Rope ends changed or are too far apart."));
        return;
    }
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    if (auto* Rope = GetWorld()->SpawnActor<ABreakawayRope>(Params))
    {
        Rope->Init(*Horse, *First, FirstSlot, *Candidate, Slot);
        ClientFeedback(TEXT("Rope connected. Get free releases it."));
    }
    else ClientFeedback(TEXT("Could not connect the rope."));
    Horse->ForceNetUpdate();
}

ABreakawayRope::ABreakawayRope()
{
    bReplicates = bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
}
void ABreakawayRope::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(ABreakawayRope, EndA); DOREPLIFETIME(ABreakawayRope, EndB);
    DOREPLIFETIME(ABreakawayRope, Maker); DOREPLIFETIME(ABreakawayRope, SlotA); DOREPLIFETIME(ABreakawayRope, SlotB);
}
void ABreakawayRope::Init(AHorseRunner& OwnerHorse, AActor& A, int32 SA, AActor& B, int32 SB)
{
    Maker = &OwnerHorse; EndA = &A; EndB = &B; SlotA = SA; SlotB = SB;
    Epochs.Add(&OwnerHorse, Paddock::Epoch(OwnerHorse));
    if (auto* Horse = Cast<AHorseRunner>(&A)) Epochs.Add(Horse, Paddock::Epoch(*Horse));
    if (auto* Horse = Cast<AHorseRunner>(&B)) Epochs.Add(Horse, Paddock::Epoch(*Horse));
    ForceNetUpdate();
}
bool ABreakawayRope::Involves(const AHorseRunner& Horse) const
{
    return Maker == &Horse || EndA == &Horse || EndB == &Horse;
}
FVector ABreakawayRope::Point(AActor* Actor, int32 Slot) const { return Endpoint(Actor, Slot); }
bool ABreakawayRope::EndpointValid(AActor* Actor, int32 Slot) const { return Eligible(Actor, Slot, Maker); }
void ABreakawayRope::BeginPlay()
{
    Super::BeginPlay();
    if (!FApp::CanEverRender()) return;
    for (int32 I=0; I<8; ++I)
    {
        lowpoly::Shape Shape;
        lowpoly::tube(Shape,{0,0,0},3,{0,0,100},3,6,0,lowpoly::paint(I < 4 ? 0xb49a70 : 0xc15136));
        auto* Mesh = NewObject<UProceduralMeshComponent>(this);
        Mesh->SetupAttachment(GetRootComponent());
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->RegisterComponent();
        LowPolyMesh::AddSection(*Mesh,0,Shape,LowPolyMesh::Paint());
        Mesh->SetVisibility(false);
        Segments.Add(Mesh);
    }
}
void ABreakawayRope::Pull(AActor* Actor, FVector Accel, FVector At) const
{
    if (auto* Horse = Cast<AHorseRunner>(Actor))
        Horse->GetCharacterMovement()->AddForce(Accel * Horse->GetCharacterMovement()->Mass);
    else if (auto* Body = Cast<UPrimitiveComponent>(Actor->GetRootComponent()); Body && Body->IsSimulatingPhysics())
        Body->AddForceAtLocation(Accel * Body->GetMass(), At);
}
void ABreakawayRope::Tick(float Delta)
{
    Super::Tick(Delta);
    if (!IsValid(EndA) || !IsValid(EndB) || !IsValid(Maker))
    {
        if (HasAuthority()) Destroy();
        return;
    }
    if (HasAuthority())
    {
        if (!IsValid(Maker->GetController()) || !EndpointValid(EndA,SlotA) || !EndpointValid(EndB,SlotB)) { Destroy(); return; }
        for (const auto& Entry : Epochs)
            if (!Entry.Key.IsValid() || Paddock::Epoch(*Entry.Key.Get()) != Entry.Value) { Destroy(); return; }
    }
    const FVector A = Point(EndA,SlotA), B = Point(EndB,SlotB), Diff = B-A;
    const double Distance = Diff.Size();
    if (HasAuthority())
    {
        if (!FMath::IsFinite(Distance) || Distance >= BreakawayRope::BreakDistance) { Destroy(); return; }
        const FVector Dir = Diff.GetSafeNormal();
        const double Speed = FVector::DotProduct(EndB->GetVelocity()-EndA->GetVelocity(),Dir);
        const FVector Force = Dir * BreakawayRope::Pull(Distance,Speed);
        Pull(EndA,Force,A); Pull(EndB,-Force,B);
    }
    const double Sag = FMath::Clamp((BreakawayRope::Slack-Distance)*.35,0.,100.);
    for (int32 I=0; I<Segments.Num(); ++I)
    {
        const bool Strained = BreakawayRope::Strained(Distance);
        const bool Visible = (I >= 4) == Strained;
        Segments[I]->SetVisibility(Visible);
        if (!Visible) continue;
        const int32 SegmentIndex = I % 4;
        auto Position = [&](double T) { return FMath::Lerp(A,B,T) - FVector(0,0,4*Sag*T*(1-T)); };
        const FVector From=Position(SegmentIndex/4.), To=Position((SegmentIndex+1)/4.), Segment=To-From;
        Segments[I]->SetWorldLocation(From);
        Segments[I]->SetWorldRotation(FRotationMatrix::MakeFromZ(Segment.GetSafeNormal()).Rotator());
        Segments[I]->SetWorldScale3D(FVector(1,1,Segment.Size()/100.));
    }
}
void UBreakawayRopeFeature::HorseReady(AHorseRunner& Horse)
{
    if (Horse.HasAuthority() && GetWorld()->GetSubsystem<UPaddockFieldFeature>() && GetWorld()->GetSubsystem<UPaddockMouthFeature>())
        AddReplicatedComponent<UBreakawayRopeComponent>(Horse);
}
void UBreakawayRopeFeature::ReleaseAll(UWorld& World)
{
    if (World.GetNetMode() == NM_Client) return;
    for (TActorIterator<AHorseRunner> It(&World); It; ++It)
        if (auto* Rope = It->FindComponentByClass<UBreakawayRopeComponent>()) Rope->ReleaseNow();
    for (TActorIterator<ABreakawayRope> It(&World); It; ++It) It->Destroy();
}
void UBreakawayRopeFeature::ReleaseFor(AActor& Endpoint)
{
    UWorld* World = Endpoint.GetWorld();
    if (!World || !Endpoint.HasAuthority()) return;
    for (TActorIterator<ABreakawayRope> It(World); It; ++It)
        if (It->HasEndpoint(Endpoint)) It->Destroy();
}
