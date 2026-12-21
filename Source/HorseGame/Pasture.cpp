#include "Pasture.h"
#include "Foundation/RidingMovement.h"
#include "Foundation/PastureFeature.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/SpringArmComponent.h"
#include "Net/UnrealNetwork.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
// Unreal units per second, from Naqeeb's stride distances at 30 fps.
constexpr float Speeds[] = {153.f, 348.f, 486.67f, 772.f};
} // namespace

// Both peers construct identical collision when the game state replicates.
APastureState::APastureState()
{
    // AInfo starts hidden, but this game state also renders the arena and its sun.
    SetHidden(false);
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Origin")));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
    auto Box = [&](const TCHAR* Name, FVector Location, FVector Scale) {
        auto* Mesh = CreateDefaultSubobject<UStaticMeshComponent>(Name);
        Mesh->SetupAttachment(RootComponent);
        Mesh->SetStaticMesh(Cube.Object);
        Mesh->SetRelativeLocation(Location);
        Mesh->SetRelativeScale3D(Scale);
        Mesh->SetCollisionProfileName(TEXT("BlockAll"));
    };
    Box(TEXT("Floor"), {0, 0, -50}, {100, 100, 1});
    Box(TEXT("East"), {5000, 0, 150}, {1, 100, 3});
    Box(TEXT("West"), {-5000, 0, 150}, {1, 100, 3});
    Box(TEXT("North"), {0, 5000, 150}, {100, 1, 3});
    Box(TEXT("South"), {0, -5000, 150}, {100, 1, 3});
    auto* Sun = CreateDefaultSubobject<UDirectionalLightComponent>(TEXT("Sun"));
    Sun->SetupAttachment(RootComponent);
    Sun->SetRelativeRotation(FRotator(-55, 35, 0));
}

bool APastureState::UsesBuiltInArena(const FString& MapName)
{
    return UWorld::RemovePIEPrefix(MapName) == TEXT("Entry");
}

// Every peer loads the same map, so each decides the same way without replication.
void APastureState::BeginPlay()
{
    Super::BeginPlay();
    if (UsesBuiltInArena(GetWorld()->GetMapName()))
        return;
    TInlineComponentArray<USceneComponent*> Parts(this);
    for (auto* Part : Parts)
    {
        Part->SetVisibility(false);
        if (auto* Primitive = Cast<UPrimitiveComponent>(Part))
            Primitive->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    }
}

APastureMode::APastureMode()
{
    DefaultPawnClass = AHorseRunner::StaticClass();
    GameStateClass = APastureState::StaticClass();
}

void APastureMode::InitGame(const FString& MapName, const FString& Options, FString& Error)
{
    Super::InitGame(MapName, Options, Error);
    if (!APastureState::UsesBuiltInArena(GetWorld()->GetMapName()))
        return;
    // Entry ships with its own start at the arena centre, where the fixed rail stands.
    for (TActorIterator<APlayerStart> It(GetWorld()); It; ++It)
        It->Destroy();
    for (int32 I = 0; I < 16; ++I)
    {
        GetWorld()->SpawnActor<APlayerStart>(FVector(-1800, (I - 7.5) * 210, 110), FRotator::ZeroRotator);
    }
}

AHorseRunner::AHorseRunner(const FObjectInitializer& Initializer)
    : Super(Initializer.SetDefaultSubobjectClass<URidingMovement>(ACharacter::CharacterMovementComponentName))
{
    PrimaryActorTick.bCanEverTick = true;
    bUseControllerRotationYaw = false;
    auto* Movement = GetCharacterMovement();
    Movement->bOrientRotationToMovement = true;
    Movement->RotationRate = FRotator(0, 270, 0);
    Movement->MaxWalkSpeed = Speeds[0];
    Movement->JumpZVelocity = 420;
    Boom = CreateDefaultSubobject<USpringArmComponent>(TEXT("Boom"));
    Boom->SetupAttachment(RootComponent);
    Boom->TargetArmLength = 600;
    Boom->SetRelativeRotation(FRotator(-20, 0, 0));
    auto* Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
    Camera->SetupAttachment(Boom, USpringArmComponent::SocketName);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Shape(TEXT("/Engine/BasicShapes/Cone.Cone"));
    Placeholder = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Placeholder"));
    Placeholder->SetupAttachment(RootComponent);
    Placeholder->SetStaticMesh(Shape.Object);
    Placeholder->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Placeholder->SetRelativeScale3D(FVector(.8, .8, 1.7));
}

float AHorseRunner::GaitSpeed(EHorseGait Gait)
{
    return Speeds[FMath::Min<uint8>(static_cast<uint8>(Gait), UE_ARRAY_COUNT(Speeds) - 1)];
}

// Features attach here on every peer, including for horses that replicate to a late joiner.
void AHorseRunner::BeginPlay()
{
    Super::BeginPlay();
    GetCharacterMovement()->AddTickPrerequisiteActor(this);
    GetWorld()->ForEachSubsystem<UPastureFeature>([this](UPastureFeature* Feature) { Feature->HorseReady(*this); });
}

void AHorseRunner::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(AHorseRunner, Gait, COND_SkipOwner);
}

void AHorseRunner::RequestGait(EHorseGait Requested)
{
    if (Gait != Requested && static_cast<uint8>(Requested) < UE_ARRAY_COUNT(Speeds))
    {
        Gait = Requested;
        ApplyGait();
    }
}

void AHorseRunner::ApplyGait()
{
    GetCharacterMovement()->MaxWalkSpeed = Speeds[static_cast<uint8>(Gait)];
}

bool AHorseRunner::CanJumpWhileFalling() const
{
    const auto* Move = Cast<URidingMovement>(GetCharacterMovement());
    return Move && Move->CanUseCoyoteJump();
}

void AHorseRunner::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    auto* PC = Cast<APlayerController>(Controller);
    if (!PC || !PC->IsLocalController())
        return;
    const FKey Keys[] = {EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four};
    // Event indices preserve the actual input order when taps share a frame.
    struct FGaitPress { uint32 Order; EHorseGait Value; };
    TArray<FGaitPress, TInlineAllocator<4>> Presses;
    if (PC->PlayerInput)
        for (int32 I = 0; I < UE_ARRAY_COUNT(Keys); ++I)
            if (const auto* Key = PC->PlayerInput->GetKeyState(Keys[I]))
                for (uint32 Order : Key->EventCounts[IE_Pressed])
                    Presses.Add({Order, static_cast<EHorseGait>(I)});
    Presses.Sort([](const FGaitPress& A, const FGaitPress& B) { return A.Order < B.Order; });
    auto& Input = RidingInput;
    const bool Active = !PC->bShowMouseCursor && !PC->IsMoveInputIgnored();
    const bool Mouse = !FRidingInput::Classic();
    if (Mouse != Input.Mouse)
    {
        Input.Mouse = Mouse;
        Input.Facing = false;
        Input.Orbit = 0;
        PC->SetControlRotation(FRotator(0, GetActorRotation().Yaw, 0));
    }
    const auto Down = [&](FKey K) { return Active && PC->IsInputKeyDown(K); };
    const bool Fast = Mouse && (Down(EKeys::LeftShift) || Down(EKeys::RightShift));
    const bool Slow = Mouse && (Down(EKeys::LeftControl) || Down(EKeys::RightControl));
    if (Active)
        for (const auto& Press : Presses)
        {
            if (Input.BeforeModifier.IsSet())
                Input.BeforeModifier = uint8(Press.Value);
            else if (Gait != Press.Value)
            {
                RequestGait(Press.Value);
                GaitSelected.Broadcast(Gait);
            }
        }
    if (Slow || Fast)
    {
        if (!Input.BeforeModifier.IsSet())
            Input.BeforeModifier = uint8(Gait);
        RequestGait(Slow ? EHorseGait::Walk : EHorseGait::Gallop);
    }
    else if (Input.BeforeModifier.IsSet())
    {
        RequestGait(EHorseGait(Input.BeforeModifier.GetValue()));
        Input.BeforeModifier.Reset();
    }

    const int Turn = int(Down(EKeys::D)) - int(Down(EKeys::A));
    const int Forward = int(Down(EKeys::W)) - int(Down(EKeys::S));
    auto* Movement = CastChecked<URidingMovement>(GetCharacterMovement());
    Movement->Steering = 0;
    if (Mouse && Active)
    {
        float X = 0, Y = 0;
        PC->GetInputMouseDelta(X, Y);
        // Holding the right button turns only the head (HorseGaze); like Alt, the mouse never steers then.
        const bool Free = Down(EKeys::LeftAlt) || Down(EKeys::RightAlt) || Down(EKeys::RightMouseButton);
        float Yaw = PC->GetControlRotation().Yaw;
        Input.Look(Yaw, X * 2.f, Y * 2.f, PC->GetInputAnalogKeyState(EKeys::MouseWheelAxis), Free, DeltaSeconds);
        if (PC->WasInputKeyJustPressed(EKeys::F5))
            Input.Cycle();
        Input.Facing |= Forward || Turn || (!Free && X != 0);
        PC->SetControlRotation(FRotator(0, Yaw, 0));
        AddMovementInput(FRidingInput::Direction(Yaw, Forward, Turn));
    }
    else if (!Mouse && Forward > 0)
    {
        Movement->Steering = int8(Turn);
        AddMovementInput(GetActorForwardVector().RotateAngleAxis(Turn * 45.f, FVector::UpVector));
    }
    Movement->FaceController = Mouse && Input.Facing;
    if (bReleaseBufferedJump)
    {
        ForgivenJumpRepeat = FMath::Max(0.f, ForgivenJumpRepeat - DeltaSeconds);
        if (Active && ForgivenJumpRepeat > 0 && Movement->IsFalling())
            Jump();
        else
        {
            StopJumping();
            bReleaseBufferedJump = false;
        }
    }
    const bool bCoyote = Movement->CanUseCoyoteJump();
    const bool bJumpPressed = Active && PC->WasInputKeyJustPressed(EKeys::SpaceBar);
    if (JumpBuffer.Consume(bJumpPressed,
                           Movement->IsMovingOnGround() || bCoyote, DeltaSeconds, Active))
    {
        Jump();
        bReleaseBufferedJump = true;
        // Repeat forgiven inputs in several predicted moves so a lost packet or
        // a small server/client landing discrepancy does not erase the jump.
        ForgivenJumpRepeat = bCoyote || !bJumpPressed ? .1f : 0.f;
    }
}
