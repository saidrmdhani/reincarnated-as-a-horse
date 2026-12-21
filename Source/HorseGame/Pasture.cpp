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
    Movement->RotationRate = FRotator(0, horse::kTurnRateDeg, 0);
    Movement->MaxWalkSpeed = horse::speed(horse::Gait::Walk);
    Movement->JumpZVelocity = horse::kJumpZVelocity;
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
    return horse::speed(horse::Gait(Gait));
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
    if (Gait != Requested && static_cast<uint8>(Requested) < horse::kGaitCount)
    {
        Gait = Requested;
        ApplyGait();
    }
}

void AHorseRunner::ApplyGait()
{
    GetCharacterMovement()->MaxWalkSpeed = horse::speed(horse::Gait(Gait));
}

bool AHorseRunner::CanJumpWhileFalling() const
{
    const auto* Move = Cast<URidingMovement>(GetCharacterMovement());
    return Move && Move->CanUseCoyoteJump();
}

void AHorseRunner::JumpOnce()
{
    if (!bClientUpdating)
        if (auto* Move = Cast<URidingMovement>(GetCharacterMovement()))
            Move->JumpRequest.Release();
    Jump();
}

void AHorseRunner::Jump()
{
    if (!bClientUpdating)
        if (auto* Move = Cast<URidingMovement>(GetCharacterMovement()))
            Move->JumpRequest.Press();
    Super::Jump();
}

void AHorseRunner::StopJumping()
{
    if (!bClientUpdating)
        if (auto* Move = Cast<URidingMovement>(GetCharacterMovement()))
            Move->JumpRequest.Release();
    Super::StopJumping();
}

void AHorseRunner::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    auto* PC = Cast<APlayerController>(Controller);
    if (!PC || !PC->IsLocalController())
    {
        if (auto* Move = Cast<URidingMovement>(GetCharacterMovement()))
            Move->JumpRequest.Release();
        JumpBuffer = {};
        bReleaseBufferedJump = false;
        ForgivenJumpRepeat = 0;
        return;
    }
    const FKey Keys[] = {EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four};
    // Event indices preserve the actual input order when taps share a frame.
    struct FGaitPress { uint32 Order; int32 Value; bool bRelative; };
    TArray<FGaitPress, TInlineAllocator<6>> Presses;
    if (PC->PlayerInput)
    {
        for (int32 I = 0; I < UE_ARRAY_COUNT(Keys); ++I)
            if (const auto* Key = PC->PlayerInput->GetKeyState(Keys[I]))
                for (uint32 Order : Key->EventCounts[IE_Pressed])
                    Presses.Add({Order, I, false});
        // The held View button reserves the D-pad for field recovery and voting.
        if (!PC->IsInputKeyDown(EKeys::Gamepad_Special_Left))
            for (const auto& Pair : {TPair<FKey, int32>(EKeys::Gamepad_DPad_Up, 1), TPair<FKey, int32>(EKeys::Gamepad_DPad_Down, -1)})
                if (const auto* Key = PC->PlayerInput->GetKeyState(Pair.Key))
                    for (uint32 Order : Key->EventCounts[IE_Pressed])
                        Presses.Add({Order, Pair.Value, true});
    }
    Presses.Sort([](const FGaitPress& A, const FGaitPress& B) { return A.Order < B.Order; });
    auto& Input = RidingInput;
    const bool Active = FRidingInput::Active(PC);
    const auto Down = [&](FKey K) { return Active && PC->IsInputKeyDown(K); };
    const auto Pressed = [&](FKey K) { return Active && PC->WasInputKeyJustPressed(K); };
    const auto Raw = [&](FKey K) { return Active && PC->PlayerInput ? PC->PlayerInput->GetRawKeyValue(K) : 0.f; };
    const float DeadZone = FRidingInput::StickDeadZone();
    const FVector2D MoveStick = FRidingInput::Stick({Raw(EKeys::Gamepad_LeftX), Raw(EKeys::Gamepad_LeftY)}, DeadZone);
    const FVector2D LookStick = FRidingInput::Stick({Raw(EKeys::Gamepad_RightX), Raw(EKeys::Gamepad_RightY)}, DeadZone, 1.5f);
    float MouseX = 0, MouseY = 0;
    if (Active)
        PC->GetInputMouseDelta(MouseX, MouseY);
    if (!MoveStick.IsNearlyZero() || !LookStick.IsNearlyZero() || Pressed(EKeys::Gamepad_FaceButton_Bottom) ||
        Pressed(EKeys::Gamepad_DPad_Up) || Pressed(EKeys::Gamepad_DPad_Down) || Pressed(EKeys::Gamepad_RightThumbstick) ||
        Pressed(EKeys::Gamepad_DPad_Left) || Pressed(EKeys::Gamepad_DPad_Right) || Pressed(EKeys::Gamepad_LeftThumbstick) ||
        Pressed(EKeys::Gamepad_FaceButton_Left) || Pressed(EKeys::Gamepad_FaceButton_Right) || Pressed(EKeys::Gamepad_FaceButton_Top) ||
        Pressed(EKeys::Gamepad_LeftShoulder) || Pressed(EKeys::Gamepad_RightShoulder) || Pressed(EKeys::Gamepad_Special_Left) ||
        Pressed(EKeys::Gamepad_LeftTrigger) || Pressed(EKeys::Gamepad_RightTrigger))
        Input.Gamepad = true;
    else if (Down(EKeys::W) || Down(EKeys::A) || Down(EKeys::S) || Down(EKeys::D) ||
             Down(EKeys::LeftShift) || Down(EKeys::RightShift) || Down(EKeys::LeftControl) || Down(EKeys::RightControl) ||
             Pressed(EKeys::SpaceBar) || Pressed(EKeys::F5) || Pressed(EKeys::One) || Pressed(EKeys::Two) ||
             Pressed(EKeys::Three) || Pressed(EKeys::Four) || Pressed(EKeys::G) || Pressed(EKeys::X) || Pressed(EKeys::V) ||
             Pressed(EKeys::F) || Pressed(EKeys::T) || Pressed(EKeys::Y) || Pressed(EKeys::N) || Pressed(EKeys::R) ||
             Pressed(EKeys::U) || Pressed(EKeys::F1) || Pressed(EKeys::Home) || Pressed(EKeys::End) ||
             !FMath::IsNearlyZero(MouseX) || !FMath::IsNearlyZero(MouseY) ||
             (Active && PC->GetInputAnalogKeyState(EKeys::MouseWheelAxis) != 0))
        Input.Gamepad = false;
    const bool Mouse = !FRidingInput::Classic() || Input.Gamepad;
    if (Mouse != Input.Mouse)
    {
        Input.Mouse = Mouse;
        Input.Facing = false;
        Input.Orbit = 0;
        PC->SetControlRotation(FRotator(0, GetActorRotation().Yaw, 0));
    }
    const bool Fast = Mouse && (Down(EKeys::LeftShift) || Down(EKeys::RightShift));
    const bool Slow = Mouse && (Down(EKeys::LeftControl) || Down(EKeys::RightControl));
    if (Active)
        for (const auto& Press : Presses)
        {
            const int32 Previous = Input.BeforeModifier.IsSet() ? Input.BeforeModifier.GetValue() : int32(Gait);
            const EHorseGait Requested = EHorseGait(FMath::Clamp(Press.bRelative ? Previous + Press.Value : Press.Value, 0, 3));
            if (Input.BeforeModifier.IsSet())
                Input.BeforeModifier = uint8(Requested);
            else if (Gait != Requested)
            {
                RequestGait(Requested);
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
        // Holding the right button turns only the head (HorseGaze); like Alt, the mouse never steers then.
        const bool Free = Down(EKeys::LeftAlt) || Down(EKeys::RightAlt) || Down(EKeys::RightMouseButton);
        float Yaw = PC->GetControlRotation().Yaw;
        const float StickRate = 150.f * FRidingInput::StickLookSpeed() * DeltaSeconds;
        const float X = LookStick.X * StickRate + MouseX * 2.f;
        const float Y = LookStick.Y * StickRate * (FRidingInput::InvertStickLook() ? -1.f : 1.f) + MouseY * 2.f;
        Input.Look(Yaw, X, Y, PC->GetInputAnalogKeyState(EKeys::MouseWheelAxis), Free, DeltaSeconds);
        if (Pressed(EKeys::F5) || Pressed(EKeys::Gamepad_RightThumbstick))
            Input.Cycle();
        Input.Facing |= Forward || Turn || !MoveStick.IsNearlyZero() || (!Free && X != 0);
        PC->SetControlRotation(FRotator(0, Yaw, 0));
        const FVector Direction = !MoveStick.IsNearlyZero()
            ? FRotator(0, Yaw, 0).RotateVector(FVector(MoveStick.Y, MoveStick.X, 0))
            : FRidingInput::Direction(Yaw, Forward, Turn);
        AddMovementInput(Direction);
    }
    else if (!Mouse && Forward > 0)
    {
        Movement->Steering = int8(Turn);
        AddMovementInput(GetActorForwardVector().RotateAngleAxis(Turn * horse::kSteerDeg, FVector::UpVector));
    }
    Movement->FaceController = Mouse && Input.Facing;
    SampleJump(Pressed(EKeys::SpaceBar) || Pressed(EKeys::Gamepad_FaceButton_Bottom),
               Down(EKeys::SpaceBar) || Down(EKeys::Gamepad_FaceButton_Bottom), DeltaSeconds, Active);
}

void AHorseRunner::SampleJump(bool bJumpPressed, bool bJumpHeld, float DeltaSeconds, bool Active)
{
    auto* Movement = CastChecked<URidingMovement>(GetCharacterMovement());
    // A correction can show the horse back on the ground it has since jumped from. A press spent
    // there is lost, because the replay returns the horse to the air before the jump is tried.
    Movement->ReplayPendingCorrection();
    if (bReleaseBufferedJump)
    {
        ForgivenJumpRepeat = FMath::Max(0.f, ForgivenJumpRepeat - DeltaSeconds);
        if (Active && ForgivenJumpRepeat > 0 && Movement->IsFalling())
            Super::Jump(); // retransmit the original input, not a fresh request
        else
        {
            StopJumping();
            bReleaseBufferedJump = false;
        }
    }
    const bool bCoyote = Movement->CanUseCoyoteJump();
    Movement->bSustainJump &= bJumpHeld;
    if (bJumpPressed)
        JumpInputPressed.Broadcast();
    if (JumpBuffer.Consume(bJumpPressed,
                           Movement->IsMovingOnGround() || bCoyote, DeltaSeconds, Active))
    {
        JumpOnce();
        Movement->bSustainJump = bJumpHeld;
        bReleaseBufferedJump = true;
        // Repeat forgiven inputs in several predicted moves so a lost packet or
        // a small server/client landing discrepancy does not erase the jump.
        ForgivenJumpRepeat = bCoyote || !bJumpPressed ? .1f : 0.f;
        JumpInputConsumed.Broadcast(!bJumpPressed, bCoyote);
    }
}
