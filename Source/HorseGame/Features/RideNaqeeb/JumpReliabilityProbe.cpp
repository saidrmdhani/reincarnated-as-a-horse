#include "Features/RideNaqeeb/JumpReliabilityProbe.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "InputKeyEventArgs.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

namespace
{
float CollisionTop(AHorseRunner& Horse)
{
    // RidingMovement sweeps a torso box 46 cm above the origin with 66 cm
    // half-height, in addition to the capsule. The test must clear both.
    return FMath::Max(112.f, Horse.GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
}

bool DivergentCeiling()
{
    return FParse::Param(FCommandLine::Get(), TEXT("JumpReliabilityServerEarly"));
}

double AuthorityMoveTime(ACharacter& Character)
{
    const auto* Move = Character.GetCharacterMovement();
    if (!Character.IsLocallyControlled() && Move->HasPredictionData_Server())
        return Move->GetPredictionData_Server_Character()->ServerAccumulatedClientTimeStamp;
    return Character.GetWorld()->GetTimeSeconds();
}
}

AJumpReliabilityCeiling::AJumpReliabilityCeiling()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    Root = CreateDefaultSubobject<USceneComponent>(TEXT("Origin"));
    SetRootComponent(Root);
    Box = CreateDefaultSubobject<UBoxComponent>(TEXT("Ceiling"));
    Box->SetupAttachment(Root);
    Box->InitBoxExtent(FVector(220, 85, 5));
    Box->SetCollisionProfileName(TEXT("BlockAll"));
}

void AJumpReliabilityCeiling::BeginPlay()
{
    Super::BeginPlay();
    // Test-only mismatch: the autonomous client sees 15 cm of clearance,
    // while the server sees 2 cm. The collision component is not replicated.
    if (HasAuthority() && DivergentCeiling())
        Box->SetRelativeLocation(FVector(0, 0, -13));
}

void UJumpReliabilityProbeFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (!FParse::Param(FCommandLine::Get(), TEXT("JumpReliabilityCorrections")))
        return;
    if (World.GetNetMode() != NM_Client)
        if (auto* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("p.NetForceClientAdjustmentPercent")))
            CVar->Set(1.f, ECVF_SetByCode);
    // Unreal logs each received correction, including location and saved-move count.
    if (auto* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("p.NetShowCorrections")))
        CVar->Set(1, ECVF_SetByCode);
}

void UJumpReliabilityProbe::BeginPlay()
{
    Super::BeginPlay();
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    Horse->MovementModeChangedDelegate.AddDynamic(this, &UJumpReliabilityProbe::MovementChanged);
    Horse->JumpInputPressed.AddUObject(this, &UJumpReliabilityProbe::InputEdge);
}

void UJumpReliabilityProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UJumpReliabilityProbe, Ceiling);
    DOREPLIFETIME(UJumpReliabilityProbe, ServerTakeoffs);
    DOREPLIFETIME(UJumpReliabilityProbe, ServerLandings);
    DOREPLIFETIME(UJumpReliabilityProbe, ServerAirTime);
    DOREPLIFETIME(UJumpReliabilityProbe, bServerCeilingVerified);
}

void UJumpReliabilityProbe::InputEdge()
{
    ++LocalEdges;
    UE_LOG(LogTemp, Display, TEXT("JumpReliability sampled edge %d round %d at %.3f"), LocalEdges, Round, GetWorld()->GetTimeSeconds());
}

void UJumpReliabilityProbe::MovementChanged(ACharacter* Character, EMovementMode Previous, uint8)
{
    auto* Move = Character->GetCharacterMovement();
    if (Character->bClientUpdating)
    {
        if (Character->IsLocallyControlled())
            ++ReplayTransitions;
        return;
    }
    const bool Takeoff = Previous != MOVE_Falling && Move->IsFalling() && Move->Velocity.Z > 0;
    const bool Landed = Previous == MOVE_Falling && Move->IsMovingOnGround();
    if (!Takeoff && !Landed)
        return;
    const float Now = GetWorld()->GetTimeSeconds();
    if (Character->HasAuthority())
    {
        if (Takeoff)
        {
            ++ServerTakeoffs;
            bServerFlight = true;
            ServerTakeoffTime = AuthorityMoveTime(*Character);
        }
        else if (bServerFlight)
        {
            ++ServerLandings;
            ServerAirTime = float(AuthorityMoveTime(*Character) - ServerTakeoffTime);
            bServerFlight = false;
        }
        Character->ForceNetUpdate();
    }
    if (Character->IsLocallyControlled())
    {
        if (Takeoff)
        {
            ++LocalTakeoffs;
            bLocalFlight = true;
            LocalTakeoffTime = Now;
        }
        else if (bLocalFlight)
        {
            ++LocalLandings;
            LocalAirTime = Now - LocalTakeoffTime;
            bLocalFlight = false;
        }
    }
    UE_LOG(LogTemp, Display, TEXT("JumpReliability %s authority %d local %d at %.3f local %d/%d server %d/%d Z %.2f"),
           Takeoff ? TEXT("takeoff") : TEXT("landing"), int(Character->HasAuthority()), int(Character->IsLocallyControlled()),
           Now, LocalTakeoffs, LocalLandings, ServerTakeoffs, ServerLandings, Character->GetActorLocation().Z);
}

void UJumpReliabilityProbe::ServerArmCeiling_Implementation()
{
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    if (Ceiling || !Horse->GetCharacterMovement()->IsMovingOnGround())
        return;
    // In the divergent test the replicated origin is higher, then only the
    // server's collision component moves down. Otherwise both sides use 2 cm.
    const float OwnerGap = DivergentCeiling() ? 15.f : 2.f;
    const FVector At = Horse->GetActorLocation() + FVector(0, 0, CollisionTop(*Horse) + OwnerGap + 5.f);
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    Ceiling = GetWorld()->SpawnActor<AJumpReliabilityCeiling>(AJumpReliabilityCeiling::StaticClass(), At, FRotator::ZeroRotator, Params);
    bServerCeilingVerified = HasClearanceFixture(*Horse);
    Horse->ForceNetUpdate();
    UE_LOG(LogTemp, Display, TEXT("JumpReliability armed ceiling %s at %s; server trace %d"), *GetNameSafe(Ceiling), *At.ToString(), int(bServerCeilingVerified));
}

float UJumpReliabilityProbe::FixtureClearance(AHorseRunner& Horse) const
{
    if (!IsValid(Ceiling))
        return -1.f;
    const FVector Top = Horse.GetActorLocation() + FVector(0, 0, CollisionTop(Horse));
    FCollisionQueryParams Query(SCENE_QUERY_STAT(JumpReliabilityCeiling), false, &Horse);
    FHitResult Hit;
    if (!GetWorld()->LineTraceSingleByChannel(Hit, Top - FVector(0, 0, 2), Top + FVector(0, 0, 25), ECC_Pawn, Query)
        || Hit.GetActor() != Ceiling)
        return -1.f;
    return float(Hit.ImpactPoint.Z - Top.Z);
}

bool UJumpReliabilityProbe::HasClearanceFixture(AHorseRunner& Horse) const
{
    const float Expected = DivergentCeiling() && !Horse.HasAuthority() ? 15.f : 2.f;
    return FMath::Abs(FixtureClearance(Horse) - Expected) < 1.5f;
}

FString UJumpReliabilityProbe::State(AHorseRunner& Horse) const
{
    return FString::Printf(TEXT("round %d stage %d age %.3f edge %d/%d local takeoff %d/%d land %d/%d "
                                "server takeoff %d/%d land %d/%d air %.3f/%.3f replay transitions %d "
                                "mode %d ceiling %d server trace %d owner gap %.2f expected %.2f"),
        Round, Stage, StageTime, LocalEdges, BaseEdges, LocalTakeoffs, BaseLocalTakeoffs, LocalLandings, BaseLocalLandings,
        ServerTakeoffs, BaseServerTakeoffs, ServerLandings, BaseServerLandings, LocalAirTime, ServerAirTime,
        ReplayTransitions, int(Horse.GetCharacterMovement()->MovementMode), int(IsValid(Ceiling)),
        int(bServerCeilingVerified), FixtureClearance(Horse), DivergentCeiling() && !Horse.HasAuthority() ? 15.f : 2.f);
}

void UJumpReliabilityProbe::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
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

void UJumpReliabilityProbe::Drive(AHorseRunner& Self, float Delta)
{
    if (Stage == 2)
        return;
    if (Elapsed > 45)
        return Fail(TEXT("timeout: ") + State(Self));
    auto* Move = Self.GetCharacterMovement();
    auto* PC = CastChecked<APlayerController>(Self.GetController());
    auto Key = [PC](EInputEvent Event)
    {
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::SpaceBar, Event, Event == IE_Pressed ? 1 : 0));
    };
    StageTime += Delta;
    if (Stage == 0)
    {
        if (Elapsed < 2 || StageTime < .6f || !Move->IsMovingOnGround())
            return;
        if (Round >= 4 && !Ceiling)
        {
            if (Elapsed - LastCeilingRequest > 1.f)
            {
                ServerArmCeiling();
                LastCeilingRequest = Elapsed;
            }
            return;
        }
        if (Round >= 4 && (!bServerCeilingVerified || !HasClearanceFixture(Self)))
            return;
        BaseEdges = LocalEdges;
        BaseLocalTakeoffs = LocalTakeoffs;
        BaseLocalLandings = LocalLandings;
        BaseServerTakeoffs = ServerTakeoffs;
        BaseServerLandings = ServerLandings;
        UE_LOG(LogTemp, Display, TEXT("JumpReliability press %s"), *State(Self));
        Key(IE_Pressed);
        bReleased = false;
        StageTime = 0;
        Stage = 1;
    }
    else if (Stage == 1)
    {
        if (!bReleased && StageTime > .16f)
        {
            Key(IE_Released);
            bReleased = true;
            UE_LOG(LogTemp, Display, TEXT("JumpReliability release %s"), *State(Self));
        }
        if (LocalEdges > BaseEdges + 1 || LocalTakeoffs > BaseLocalTakeoffs + 1 ||
            ServerTakeoffs > BaseServerTakeoffs + 1 || LocalLandings > BaseLocalLandings + 1 ||
            ServerLandings > BaseServerLandings + 1)
            return Fail(TEXT("duplicate input or jump: ") + State(Self));
        if (StageTime < 1.2f || !bReleased || !Move->IsMovingOnGround() || LocalEdges != BaseEdges + 1 ||
            LocalTakeoffs != BaseLocalTakeoffs + 1 || LocalLandings != BaseLocalLandings + 1 ||
            ServerTakeoffs != BaseServerTakeoffs + 1 || ServerLandings != BaseServerLandings + 1)
            return;
        if (Round >= 4 && (ServerAirTime > .135f || ServerAirTime < 0 ||
                           (!DivergentCeiling() && LocalAirTime > .135f) || !HasClearanceFixture(Self)))
            return Fail(TEXT("low ceiling did not produce an early landing: ") + State(Self));
        UE_LOG(LogTemp, Display, TEXT("JumpReliability round complete %s"), *State(Self));
        ++Round;
        StageTime = 0;
        if (Round == 6)
        {
            Stage = 2;
            Pass(FString::Printf(TEXT("four ordinary and two low-ceiling taps each produced one owner/server jump; replay transitions %d"), ReplayTransitions));
        }
        else
            Stage = 0;
    }
}
