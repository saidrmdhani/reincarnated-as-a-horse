#include "Features/RailFixture/RailFixture.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Pasture.h"
#include "UObject/ConstructorHelpers.h"

FTransform PastureRail::FixedTransform()
{
    return FTransform(FRotator::ZeroRotator, FVector::ZeroVector);
}

FVector PastureRail::ToRailSpace(const FTransform& Rail, const FVector& World)
{
    return Rail.InverseTransformPositionNoScale(World);
}

TOptional<FVector2f> PastureRail::TakeoffWindow(float Speed, float JumpZVelocity, float GravityZ, float CapsuleRadius, float Margin)
{
    if (const auto W = rail::takeoffWindow(Speed, JumpZVelocity, GravityZ, CapsuleRadius, Margin))
        return FVector2f(W->earliest, W->latest);
    return {};
}

ARailFixture::ARailFixture()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Ground")));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
    Box = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Box"));
    Box->SetupAttachment(RootComponent);
    Box->SetStaticMesh(Cube.Object);
    Box->SetCollisionProfileName(TEXT("BlockAll"));
    // The engine cube is 100 units on each side and centred on its origin.
    Box->SetRelativeScale3D(FVector(PastureRail::Thickness, PastureRail::Length, PastureRail::Height) / 100);
    Box->SetRelativeLocation(FVector(0, 0, PastureRail::Height / 2));
}

void URailFixtureFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() != NM_Client)
        World.SpawnActor<ARailFixture>(ARailFixture::StaticClass(), PastureRail::FixedTransform());
}

namespace
{
ARailFixture* FindRail(UWorld* World)
{
    TActorIterator<ARailFixture> It(World);
    return It ? *It : nullptr;
}

AHorseRunner* FindPeer(UWorld* World, const AHorseRunner& Self)
{
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (*It != &Self)
            return *It;
    return nullptr;
}
} // namespace

void URailJumpProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    auto* Rail = FindRail(GetWorld());
    auto* Peer = FindPeer(GetWorld(), Self);
    if (!Rail || !Peer)
        return;
    const FVector Local = Rail->ToRailSpace(Self.GetActorLocation());
    if (Lane == 0)
    {
        // Keep the two horses on separate halves of the rail without crossing paths.
        Lane = Local.Y < Rail->ToRailSpace(Peer->GetActorLocation()).Y ? -80 : 80;
        Self.RequestGait(EHorseGait::Gallop);
        UE_LOG(LogTemp, Display, TEXT("RailJumpProbe: start at rail-space %s, peer %s, lane %.0f"), *Local.ToCompactString(),
               *Rail->ToRailSpace(Peer->GetActorLocation()).ToCompactString(), Lane);
    }
    if (Local.X < 400)
    {
        const FVector Heading = FVector(250, Lane - Local.Y, 0).GetSafeNormal();
        Self.AddMovementInput(Rail->GetActorTransform().TransformVectorNoScale(Heading));
    }
    if (!bJump)
    {
        if (Local.X > 0)
            Fail(FString::Printf(TEXT("own horse passed the rail plane at rail-space %s in lane %.0f"), *Local.ToCompactString(), Lane));
        return;
    }
    const auto* Movement = Self.GetCharacterMovement();
    const auto Window = PastureRail::TakeoffWindow(AHorseRunner::GaitSpeed(EHorseGait::Gallop), Movement->JumpZVelocity,
                                                   Movement->GetGravityZ(), Self.GetCapsuleComponent()->GetScaledCapsuleRadius(), 5); // lint-ok: capsule-as-body jump clearance is the capsule's; Foundation bodyClearsRailInsideCapsuleWindow covers the boxes
    if (!Window)
        return Fail(TEXT("the current jump cannot clear the rail at a gallop"));
    if (JumpedAt < 0 && Local.X >= (Window->X + Window->Y) / 2)
    {
        Self.Jump();
        JumpedAt = Elapsed;
    }
    else if (JumpedAt >= 0 && Elapsed - JumpedAt > .2)
        Self.StopJumping();
    if (JumpedAt >= 0 && Local.X < 0 && Elapsed - JumpedAt > 1.5)
        Fail(FString::Printf(TEXT("stopped at rail-space X %.0f after jumping"), Local.X));
}

void URailJumpProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    auto* Rail = FindRail(GetWorld());
    if (!Rail)
        return;
    const FVector Local = Rail->ToRailSpace(Peer.GetActorLocation());
    const float Bottom = Local.Z - Peer.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    const bool bOverRail = FMath::Abs(Local.Y) < PastureRail::Length / 2;
    bApproached |= Local.X < -150 && bOverRail;
    if (FMath::Abs(Local.X) < 60)
        HighestOver = FMath::Max(HighestOver, Bottom);
    if (!bJump)
    {
        if (bApproached && Local.X > 0)
            Fail(FString::Printf(TEXT("peer passed through the rail at rail-space Y %.0f"), Local.Y));
        else if (bApproached && Local.X > -100 && Peer.GetVelocity().Size2D() < 50)
            Pass(FString::Printf(TEXT("peer stopped at rail-space X %.0f without jumping"), Local.X));
        else if (Elapsed > 12)
            Fail(FString::Printf(TEXT("peer at rail-space %s moving %s, approached %d"), *Local.ToCompactString(), *Peer.GetVelocity().ToCompactString(), bApproached));
        return;
    }
    if (!bApproached || Local.X < 150)
        return;
    const float Forward = Rail->GetActorTransform().InverseTransformVectorNoScale(Peer.GetVelocity()).X;
    if (bOverRail && Forward > 500)
        Pass(FString::Printf(TEXT("peer cleared the rail at %.0f cm/s, hooves %.0f cm up near the rail"), Forward, HighestOver));
    else
        Fail(FString::Printf(TEXT("peer passed at rail-space Y %.0f moving %.0f cm/s"), Local.Y, Forward));
}
