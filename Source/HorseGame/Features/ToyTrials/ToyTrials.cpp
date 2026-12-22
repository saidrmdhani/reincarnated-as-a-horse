#include "Features/ToyTrials/ToyTrials.h"
#include "Features/ToyTrials/TrialBallShape.h"
#include "Features/ToyTrials/TrialShelf.h"
#include "Features/PaddockField/PaddockField.h"
#include "Features/PaddockMouth/PaddockMouth.h"
#include "Features/BreakawayRope/BreakawayRope.h"
#include "Components/BoxComponent.h"
#include "Components/AudioComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/LowPolyMesh.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "ProceduralMeshComponent.h"
#include "Sound/SoundWaveProcedural.h"

UTrialInteractionComponent::UTrialInteractionComponent()
{
    SetIsReplicatedByDefault(true);
}

void UTrialInteractionComponent::Use()
{
    if (auto* Horse = Cast<AHorseRunner>(GetOwner())) ServerUse(Paddock::Epoch(*Horse));
}
void UTrialInteractionComponent::GetFree() { ServerFree(); }
void UTrialInteractionComponent::ServerFree_Implementation() { ReleaseNow(); }
FString UTrialInteractionComponent::Feedback() const
{
    return GetWorld() && GetWorld()->GetTimeSeconds() < FeedbackUntil ? LastFeedback : FString();
}
void UTrialInteractionComponent::ClientFeedback_Implementation(const FString& Message)
{
    LastFeedback = Message;
    FeedbackUntil = GetWorld()->GetTimeSeconds() + 3.;
}

void UTrialInteractionComponent::ReleaseNow()
{
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    if (!Horse || !Horse->HasAuthority() || !GetWorld()) return;
    for (TActorIterator<ATrialShelfObject> It(GetWorld()); It; ++It)
        if (It->WornBy() == Horse) { It->RemoveFrom(*Horse); ClientFeedback(TEXT("Prop removed.")); }
}

void UTrialInteractionComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    ReleaseNow();
    Super::EndPlay(Reason);
}

void UTrialInteractionComponent::ServerUse_Implementation(uint32 Epoch)
{
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    if (!Horse || !Horse->IsPlayerControlled() || Epoch != Paddock::Epoch(*Horse) || Paddock::Down(*Horse))
        return ClientFeedback(TEXT("Stand up and try again."));
    for (TActorIterator<ATrialShelfObject> It(GetWorld()); It; ++It)
        if (It->WornBy() == Horse) { It->RemoveFrom(*Horse); return ClientFeedback(TEXT("Prop removed.")); }
    auto* Mouth = Horse->FindComponentByClass<UPaddockMouth>();
    if (auto* Object = Mouth ? Cast<ATrialShelfObject>(Mouth->Held()) : nullptr; Object && Object->UseBy(*Horse))
        return ClientFeedback(Object->Number == int32(toytrials::Shelf::Apple) ? TEXT("Apple eaten.") : TEXT("Prop on. Use again or get free to remove."));
    ClientFeedback(TEXT("Hold a barrel, bucket or apple first."));
}

void ATrialShelfObject::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(ATrialShelfObject, Wearer);
    DOREPLIFETIME(ATrialShelfObject, bEaten);
    DOREPLIFETIME(ATrialShelfObject, bRecovering);
    DOREPLIFETIME(ATrialShelfObject, Bend);
}

void ATrialShelfObject::BeginPlay()
{
    Super::BeginPlay();
    HomePosition = GetActorLocation();
    HomeRotation = GetActorQuat();
    const auto Trial = static_cast<toytrials::Shelf>(Number);
    const auto Size = toytrials::extent(Trial);
    Extent = FVector(Size.x, Size.y, Size.z);
    auto* RootBox = CastChecked<UBoxComponent>(GetRootComponent());
    RootBox->SetBoxExtent(Extent);
    if (Trial == toytrials::Shelf::Apple || Trial == toytrials::Shelf::Barrel)
    {
        // A round contact patch gives the apple and barrel a rolling interaction.
        // Keep a narrow box for the barrel's ends and weld the sphere to its body.
        RootBox->SetBoxExtent(Trial == toytrials::Shelf::Apple ? FVector(1) : FVector(20,20,Extent.Z));
        auto* Round = NewObject<USphereComponent>(this);
        Round->InitSphereRadius(Trial == toytrials::Shelf::Apple ? 22 : 46);
        Round->SetCollisionProfileName(TEXT("PhysicsActor"));
        Round->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
        Round->SetGenerateOverlapEvents(false);
        Round->SetWorldTransform(GetActorTransform());
        Round->RegisterComponent();
        Round->AttachToComponent(RootBox, FAttachmentTransformRules(EAttachmentRule::KeepWorld, true));
    }
    if (Trial == toytrials::Shelf::Trampoline || Trial == toytrials::Shelf::Ramp)
        RootBox->SetSimulatePhysics(false);
    else
        RootBox->BodyInstance.UpdateMassProperties();
    if (FApp::CanEverRender())
    {
        TArray<UProceduralMeshComponent*> OldMeshes;
        GetComponents(OldMeshes);
        for (auto* Mesh : OldMeshes) Mesh->DestroyComponent();
        auto* Mesh = NewObject<UProceduralMeshComponent>(this);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetupAttachment(GetRootComponent());
        Mesh->RegisterComponent();
        LowPolyMesh::AddSection(*Mesh, 0, toytrials::shape(Trial), LowPolyMesh::Paint());
        if (Trial == toytrials::Shelf::Branch)
        {
            BranchTip = NewObject<UProceduralMeshComponent>(this);
            BranchTip->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            BranchTip->SetupAttachment(GetRootComponent());
            BranchTip->RegisterComponent();
            LowPolyMesh::AddSection(*BranchTip, 0, toytrials::branchTip(), LowPolyMesh::Paint());
            OnRep_Bend();
        }
    }
    OnRep_State();
}

void ATrialShelfObject::OnRep_State()
{
    auto* RootBox = CastChecked<UBoxComponent>(GetRootComponent());
    const bool Free = !Wearer && !bEaten && !bRecovering;
    SetActorHiddenInGame(bEaten);
    SetActorEnableCollision(Free);
    const auto Trial = static_cast<toytrials::Shelf>(Number);
    if (Trial != toytrials::Shelf::Ramp && Trial != toytrials::Shelf::Trampoline)
        RootBox->SetSimulatePhysics(Free);
}

void ATrialShelfObject::OnRep_Bend()
{
    if (BranchTip) BranchTip->SetRelativeRotation(FRotator(0, Bend, 0));
}

bool ATrialShelfObject::FindSafePlacement(FVector& Out) const
{
    FCollisionQueryParams Query(SCENE_QUERY_STAT(TrialWearDrop), false, this);
    for (int32 I = 0; I < 24; ++I)
    {
        const double Radius = I < 8 ? 180. : I < 16 ? 340. : 500.;
        FVector At = RecoveryAnchor + FRotator(0, (I % 8) * 45., 0).Vector() * Radius;
        At.Z = UPaddockFieldFeature::GroundZ(*GetWorld(), At.X, At.Y) + Extent.Z + 4.;
        if (!GetWorld()->OverlapBlockingTestByChannel(At, HomeRotation, ECC_Pawn,
                                                       FCollisionShape::MakeBox(Extent + FVector(2)), Query))
        { Out = At; return true; }
    }
    return false;
}

void ATrialShelfObject::BeginRecovery(FVector Near)
{
    UBreakawayRopeFeature::ReleaseFor(*this);
    auto* RootBox = CastChecked<UBoxComponent>(GetRootComponent());
    RootBox->SetSimulatePhysics(false);
    SetActorEnableCollision(false);
    DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
    Wearer = nullptr;
    bWornActive = false;
    bRecovering = true;
    RecoveryAnchor = Near;
    FVector Safe;
    if (FindSafePlacement(Safe))
    {
        SetActorLocationAndRotation(Safe, HomeRotation, false, nullptr, ETeleportType::TeleportPhysics);
        bRecovering = false;
    }
    else
        SetActorLocation(Near + FVector(0, 0, 300), false, nullptr, ETeleportType::TeleportPhysics);
    NextRecovery = GetWorld()->GetTimeSeconds() + .25;
    OnRep_State();
    ForceNetUpdate();
}

bool ATrialShelfObject::UseBy(AHorseRunner& Horse)
{
    if (!HasAuthority() || !toytrials::canUse(static_cast<toytrials::Shelf>(Number), Holder(0) == &Horse,
                                               Wearer != nullptr || bWornActive, bEaten, bRecovering)) return false;
    UBreakawayRopeFeature::ReleaseFor(*this);
    Paddock::Release(Horse);
    if (static_cast<toytrials::Shelf>(Number) == toytrials::Shelf::Apple)
        bEaten = true;
    else
    {
        Wearer = &Horse;
        bWornActive = true;
        auto* RootBox = CastChecked<UBoxComponent>(GetRootComponent());
        RootBox->SetSimulatePhysics(false);
        SetActorEnableCollision(false);
        AttachToComponent(Horse.GetRootComponent(), FAttachmentTransformRules::SnapToTargetNotIncludingScale);
        const bool bBarrel = static_cast<toytrials::Shelf>(Number) == toytrials::Shelf::Barrel;
        SetActorRelativeLocation(bBarrel ? FVector(0, 0, 15) : FVector(125, 0, 75));
        SetActorRelativeRotation(bBarrel ? FRotator(0, 0, 90) : FRotator(180, 0, 0));
    }
    OnRep_State();
    ForceNetUpdate();
    return true;
}

void ATrialShelfObject::RemoveFrom(AHorseRunner& Horse)
{
    if (HasAuthority() && Wearer == &Horse) BeginRecovery(Horse.GetActorLocation());
}

void ATrialShelfObject::ResetToy()
{
    if (!HasAuthority()) return;
    NextBounce = NextBell = NextRecovery = 0;
    BranchAngle = Bend = 0;
    bWasHeld = false;
    PreviousVelocity = FVector::ZeroVector;
    OnRep_Bend();
    if (bWornActive || Wearer || bEaten || bRecovering)
    {
        bEaten = false;
        BeginRecovery(HomePosition);
        return;
    }
    if (auto* Horse = Holder(0))
    {
        Paddock::Release(*Horse);
        ReleaseGrip(Horse);
    }
    FCollisionQueryParams Query(SCENE_QUERY_STAT(TrialShelfReset), false, this);
    if (GetWorld()->OverlapBlockingTestByChannel(HomePosition, HomeRotation, ECC_Pawn,
                                                  FCollisionShape::MakeBox(Extent + FVector(2)), Query)) return;
    if (static_cast<toytrials::Shelf>(Number) != toytrials::Shelf::Trampoline &&
        static_cast<toytrials::Shelf>(Number) != toytrials::Shelf::Ramp)
        Super::ResetToy();
}

void ATrialShelfObject::Kick(FVector Impulse, FVector Contact)
{
    if (!HasAuthority()) return;
    if (static_cast<toytrials::Shelf>(Number) == toytrials::Shelf::Ramp ||
        static_cast<toytrials::Shelf>(Number) == toytrials::Shelf::Trampoline || Wearer || bEaten || bRecovering) return;
    Super::Kick(Impulse, Contact);
    if (static_cast<toytrials::Shelf>(Number) == toytrials::Shelf::Bell && GetWorld()->GetTimeSeconds() >= NextBell)
    {
        NextBell = GetWorld()->GetTimeSeconds() + 1.;
        RingBell();
    }
}

void ATrialShelfObject::RingBell_Implementation()
{
    if (GetNetMode() == NM_DedicatedServer) return;
    if (!BellVoice)
    {
        BellVoice = NewObject<UAudioComponent>(this);
        BellVoice->SetAutoActivate(false);
        BellVoice->SetupAttachment(GetRootComponent());
        BellVoice->bStopWhenOwnerDestroyed = true;
        BellVoice->bAllowSpatialization = true;
        FSoundAttenuationSettings Settings;
        Settings.bSpatialize = true;
        Settings.bAttenuate = true;
        Settings.AttenuationShapeExtents = FVector(300, 0, 0);
        Settings.FalloffDistance = 2000;
        BellVoice->SetOverrideAttenuation(true);
        BellVoice->SetAttenuationOverrides(Settings);
        BellVoice->RegisterComponent();
    }
    BellVoice->Stop();
    auto* Wave = NewObject<USoundWaveProcedural>(BellVoice);
    Wave->SetSampleRate(22050);
    Wave->NumChannels = 1;
    Wave->Duration = .5f;
    const auto Samples = toytrials::bell();
    Wave->QueueAudio(reinterpret_cast<const uint8*>(Samples.data()), int32(Samples.size() * sizeof(int16)));
    BellVoice->SetSound(Wave);
    BellVoice->SetVolumeMultiplier(.35f);
    BellVoice->Play();
}

bool ATrialShelfObject::Rescue()
{
    if (!HasAuthority() || Holder(0)) return false;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(TrialShelfRescue), false, this);
    if (GetWorld()->OverlapBlockingTestByChannel(HomePosition, HomeRotation, ECC_Pawn,
                                                  FCollisionShape::MakeBox(Extent + FVector(2)), Query)) return false;
    ResetToy();
    return true;
}

void ATrialShelfObject::Tick(float DeltaSeconds)
{
    AActor::Tick(DeltaSeconds);
    if (!HasAuthority()) return;
    auto* RootBox = CastChecked<UBoxComponent>(GetRootComponent());
    const auto Trial = static_cast<toytrials::Shelf>(Number);
    if (bWornActive || Wearer)
    {
        if (!IsValid(Wearer) || !Wearer->IsPlayerControlled() || Paddock::Down(*Wearer))
            BeginRecovery(GetActorLocation());
        return;
    }
    if (bEaten) return;
    if (bRecovering)
    {
        if (GetWorld()->GetTimeSeconds() >= NextRecovery)
        {
            FVector Safe;
            if (FindSafePlacement(Safe))
            {
                SetActorLocationAndRotation(Safe, HomeRotation, false, nullptr, ETeleportType::TeleportPhysics);
                bRecovering = false;
                OnRep_State();
                ForceNetUpdate();
            }
            NextRecovery = GetWorld()->GetTimeSeconds() + .25;
        }
        return;
    }
    if (Trial == toytrials::Shelf::Branch)
    {
        AHorseRunner* HolderHorse = Holder(0);
        const bool Held = IsValid(HolderHorse);
        const double Side = Held ? FVector::DotProduct(HolderHorse->GetVelocity() - GetVelocity(), GetActorRightVector()) : 0.;
        BranchAngle = toytrials::branchStep(BranchAngle, Held ? toytrials::branchTarget(Side) : 0., DeltaSeconds);
        if (bWasHeld && !Held)
            RootBox->AddImpulse(GetActorRightVector() * FMath::Clamp(BranchAngle * 90., -2200., 2200.));
        bWasHeld = Held;
        const int8 NewBend = int8(FMath::RoundToInt(BranchAngle));
        if (NewBend != Bend) { Bend = NewBend; OnRep_Bend(); ForceNetUpdate(); }
    }
    if (Trial == toytrials::Shelf::Ramp) return;
    if (Trial == toytrials::Shelf::Trampoline)
    {
        const double Now = GetWorld()->GetTimeSeconds();
        if (Now < NextBounce) return;
        for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        {
            const FVector Local = GetActorTransform().InverseTransformPosition(It->GetActorLocation());
            const double Feet = Local.Z - It->GetSimpleCollisionHalfHeight();
            const double Up = toytrials::bounce(-It->GetVelocity().Z);
            if (Up && FMath::Abs(Local.X) < Extent.X && FMath::Abs(Local.Y) < Extent.Y &&
                Feet >= Extent.Z - 12 && Feet <= Extent.Z + 35 && It->GetCharacterMovement()->IsFalling())
            {
                It->LaunchCharacter(FVector(0,0,Up), false, true);
                NextBounce = Now + .6;
                break;
            }
        }
        if (Now < NextBounce) return;
        for (TActorIterator<APaddockToy> It(GetWorld()); It; ++It)
        {
            if (*It == this || !It->CountsAsBalanceBale() || It->Holder(0)) continue;
            auto* Other = Cast<UPrimitiveComponent>(It->GetRootComponent());
            if (!Other || !Other->IsSimulatingPhysics()) continue;
            const FVector Local = GetActorTransform().InverseTransformPosition(It->GetActorLocation());
            const double Feet = Local.Z - 21.;
            const double Up = toytrials::bounce(-Other->GetPhysicsLinearVelocity().Z);
            if (Up && FMath::Abs(Local.X) < Extent.X && FMath::Abs(Local.Y) < Extent.Y &&
                Feet >= Extent.Z - 12 && Feet <= Extent.Z + 35)
            {
                Other->AddImpulse(FVector(0,0,Up), NAME_None, true);
                NextBounce = Now + .6;
                break;
            }
        }
        return;
    }
    const FVector At = GetActorLocation();
    if (At.Z < -200 || At.X < -4800 || At.X > 3200 || FMath::Abs(At.Y) > 4500)
    {
        ResetToy();
        RootBox->SetPhysicsLinearVelocity(FVector::ZeroVector);
        return;
    }
    const FVector Velocity = RootBox->GetPhysicsLinearVelocity();
    if (Trial == toytrials::Shelf::Bell)
    {
        const double Now = GetWorld()->GetTimeSeconds();
        const bool Impact = (Velocity - PreviousVelocity).Size() > 150.;
        const bool MovingCarrier = Holder(0) && Velocity.Size2D() > 240.;
        if ((Impact || MovingCarrier) && Now >= NextBell)
        {
            NextBell = Now + 1.;
            RingBell();
        }
        PreviousVelocity = Velocity;
    }
    if (Velocity.SizeSquared() > 1450. * 1450.)
        RootBox->SetPhysicsLinearVelocity(Velocity.GetClampedToMaxSize(1450));
}

ATrialBall::ATrialBall()
{
    RoundContact = CreateDefaultSubobject<USphereComponent>(TEXT("RoundContact"));
    RoundContact->InitSphereRadius(toytrials::BallRadius);
    RoundContact->SetCollisionProfileName(TEXT("PhysicsActor"));
    RoundContact->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
    RoundContact->SetGenerateOverlapEvents(false);
    RoundContact->SetupAttachment(GetRootComponent());
}

void ATrialBall::BeginPlay()
{
    Super::BeginPlay();
    HomePosition = GetActorLocation();
    // The inherited root owns the welded rigid body and all grip/kick forces.
    // Keep its own shape inside the round contact surface.
    auto* RootBox = CastChecked<UBoxComponent>(GetRootComponent());
    RootBox->SetBoxExtent(FVector(1));
    // The parent starts simulating in BeginPlay. Reattach after that transition
    // with welding explicitly requested, so the sphere joins the root body.
    RoundContact->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
    RoundContact->AttachToComponent(RootBox, FAttachmentTransformRules(EAttachmentRule::KeepWorld, true));
    RootBox->BodyInstance.UpdateMassProperties();
    if (FApp::CanEverRender())
    {
        TArray<UProceduralMeshComponent*> OldMeshes;
        GetComponents(OldMeshes);
        for (auto* Mesh : OldMeshes)
            Mesh->DestroyComponent();
        auto* Mesh = NewObject<UProceduralMeshComponent>(this);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetupAttachment(GetRootComponent());
        Mesh->RegisterComponent();
        LowPolyMesh::AddSection(*Mesh, 0, toytrials::ball(), LowPolyMesh::Paint());
    }
}

void ATrialBall::ResetToy()
{
    if (!HasAuthority())
        return;
    if (auto* Horse = Holder(0))
    {
        Paddock::Release(*Horse);
        ReleaseGrip(Horse);
    }
    FCollisionQueryParams Query(SCENE_QUERY_STAT(TrialBallReset), false, this);
    if (!GetWorld()->OverlapBlockingTestByChannel(HomePosition, FQuat::Identity, ECC_Pawn,
        FCollisionShape::MakeSphere(toytrials::BallRadius + 2), Query))
        Super::ResetToy();
}

bool ATrialBall::Rescue()
{
    if (!HasAuthority() || Holder(0))
        return false;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(TrialBallRescue), false, this);
    if (GetWorld()->OverlapBlockingTestByChannel(HomePosition, FQuat::Identity, ECC_Pawn,
        FCollisionShape::MakeSphere(toytrials::BallRadius + 2), Query))
        return false;
    Super::ResetToy();
    return true;
}

void ATrialBall::Tick(float DeltaSeconds)
{
    // The bale's lost-object recovery assumes a much smaller box. Use the
    // ball's actual bounds and avoid returning it into an occupied space.
    AActor::Tick(DeltaSeconds);
    if (!HasAuthority())
        return;
    auto* RootBox = CastChecked<UBoxComponent>(GetRootComponent());
    const FVector At = GetActorLocation();
    if (At.Z < -200 || At.X < -4800 || At.X > 3200 || FMath::Abs(At.Y) > 4500)
    {
        ResetToy();
        RootBox->SetPhysicsLinearVelocity(FVector::ZeroVector);
        return;
    }
    const FVector Velocity = RootBox->GetPhysicsLinearVelocity();
    if (Velocity.SizeSquared() > 1450. * 1450.)
        RootBox->SetPhysicsLinearVelocity(Velocity.GetClampedToMaxSize(1450));
}

void UToyTrialsFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_Client || !World.GetSubsystem<UPaddockFieldFeature>()
        || !World.GetSubsystem<UPaddockToysFeature>() || !APastureState::UsesBuiltInArena(World.GetMapName()))
        return;
    FString Selected;
    FParse::Value(FCommandLine::Get(), TEXT("ToyTrial="), Selected);
    const auto Trial = toytrials::choice(TCHAR_TO_UTF8(*Selected));
    constexpr double X = 200, Y = 750;
    const auto Size = toytrials::extent(Trial);
    const FVector At(X, Y, UPaddockFieldFeature::GroundZ(World, X, Y) + Size.z + (Trial == toytrials::Shelf::Ramp ? 40 : 4));
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButDontSpawnIfColliding;
    if (Trial == toytrials::Shelf::Ball)
        World.SpawnActor<ATrialBall>(ATrialBall::StaticClass(), FTransform(FRotator::ZeroRotator, At), Params);
    else
    {
        const FRotator Facing = Trial == toytrials::Shelf::Ramp ? FRotator(-12,0,0) : FRotator::ZeroRotator;
        const FTransform Home(Facing, At);
        Params.bDeferConstruction = true;
        if (auto* Object = World.SpawnActor<ATrialShelfObject>(ATrialShelfObject::StaticClass(), Home, Params))
        {
            Object->Number = static_cast<int32>(Trial);
            Object->FinishSpawning(Home);
        }
    }
}

void UToyTrialsFeature::HorseReady(AHorseRunner& Horse)
{
    if (Horse.GetWorld()->GetSubsystem<UPaddockFieldFeature>()) AddReplicatedComponent<UTrialInteractionComponent>(Horse);
}
