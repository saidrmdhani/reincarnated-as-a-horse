#include "Features/RideNaqeeb/JumpReliabilityProbe.h"
#include "Features/RideNaqeeb/JumpProbeTiming.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "Foundation/RidingMovement.h"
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

float DivergentOwnerGap()
{
    return riding_probe::ownerGap(FParse::Param(FCommandLine::Get(), TEXT("JumpReliabilityCorrections")));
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
    // Test-only mismatch: the autonomous client sees 9 or 15 cm of clearance,
    // while the server sees 2 cm. The collision component is not replicated.
    if (HasAuthority() && DivergentCeiling())
        Box->SetRelativeLocation(FVector(0, 0, 2.f - DivergentOwnerGap()));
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
    Horse->JumpInputConsumed.AddUObject(this, &UJumpReliabilityProbe::InputConsumed);
    if (Horse->HasAuthority())
        CastChecked<URidingMovement>(Horse->GetCharacterMovement())->ServerMoveObserved.AddUObject(this, &UJumpReliabilityProbe::AuthorityMove);
    // Sample after the actor handles input, but before movement consumes it or
    // replays a received correction. This is only a test fixture dependency.
    AddTickPrerequisiteActor(Horse);
    Horse->GetCharacterMovement()->AddTickPrerequisiteComponent(this);
}

void UJumpReliabilityProbe::InputConsumed(bool bBuffered, bool bCoyote)
{
    ++LocalConsumptions;
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    const auto* Move = CastChecked<URidingMovement>(Horse->GetCharacterMovement());
    const bool Grounded = Move->IsMovingOnGround();
    const bool CoyoteValid = bCoyote && Move->CanUseCoyoteJump();
    if (Stage == 1 && !bBuffered && !bCoyote && Grounded)
        bOwnerJumpRequest = true;
    // The baseline must demonstrate a grounded buffer. In the separate
    // correction scenario, record coyote consumption as a distinct outcome:
    // the adjustment itself may have changed the movement mode.
    const bool CorrectionCase = FParse::Param(FCommandLine::Get(), TEXT("JumpReliabilityCorrections"));
    if (Stage == 5 && bBufferedEdge && bBuffered && (Grounded || (CorrectionCase && CoyoteValid)))
    {
        bBufferedRequest = true;
        bBufferedConsumedCoyote = CoyoteValid;
    }
    UE_LOG(LogTemp, Display, TEXT("JumpReliability consumed %d stage %d buffered %d coyote %d valid %d grounded %d replay %d"),
           LocalConsumptions, Stage, int(bBuffered), int(bCoyote), int(CoyoteValid), int(Grounded), int(Horse->bClientUpdating));
    if (FParse::Param(FCommandLine::Get(), TEXT("JumpReliabilityMoves")) && !Horse->HasAuthority() && Move->HasPredictionData_Client())
        if (const auto* Data = Move->GetPredictionData_Client_Character())
            UE_LOG(LogTemp, Display, TEXT("JumpReliability owner consumed at client timestamp %.6f; saved moves %d"),
                   Data->CurrentTimeStamp, Data->SavedMoves.Num());
}

void UJumpReliabilityProbe::AuthorityMove(float TimeStamp, uint8 Flags)
{
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    const auto* Move = CastChecked<URidingMovement>(Horse->GetCharacterMovement());
    // This observes an actual remote movement flag after both watched landings.
    // It cannot associate the flag with a particular action or force packet loss.
    if (bGroundedRetryArmed && !bGroundedRetryObserved &&
        ServerTakeoffs == RetryBaseTakeoffs + 2 && ServerLandings == RetryBaseLandings + 2 &&
        Move->IsMovingOnGround() && (Flags & FSavedMove_Character::FLAG_JumpPressed))
    {
        bGroundedRetryObserved = true;
        RetryObservedMoveTime = AuthorityMoveTime(*Horse);
        Horse->ForceNetUpdate();
        UE_LOG(LogTemp, Display, TEXT("JumpReliability observed grounded jump flag after watched landings at %.6f"), TimeStamp);
    }
    if (!FParse::Param(FCommandLine::Get(), TEXT("JumpReliabilityMoves")))
        return;
    // The movement component emits this after decoding flags and before
    // CheckJumpInput, including moves without a jump flag for context.
    UE_LOG(LogTemp, Display, TEXT("JumpReliability decoded %s timestamp %.6f flags 0x%02x jump %d mode %d Z %.2f Vz %.2f pressed %d wasJumping %d count %d coyote %.3f"),
           *Horse->GetName(), TimeStamp, uint32(Flags), int(!!(Flags & FSavedMove_Character::FLAG_JumpPressed)),
           int(Move->MovementMode), Horse->GetActorLocation().Z, Move->Velocity.Z, int(Horse->bPressedJump),
           int(Horse->bWasJumping), Horse->JumpCurrentCount, Move->CoyoteTimeLeft);
}

void UJumpReliabilityProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UJumpReliabilityProbe, Ceiling);
    DOREPLIFETIME(UJumpReliabilityProbe, ServerTakeoffs);
    DOREPLIFETIME(UJumpReliabilityProbe, ServerLandings);
    DOREPLIFETIME(UJumpReliabilityProbe, ServerAirTime);
    DOREPLIFETIME(UJumpReliabilityProbe, bServerCeilingVerified);
    DOREPLIFETIME(UJumpReliabilityProbe, bGroundedRetryArmed);
    DOREPLIFETIME(UJumpReliabilityProbe, bGroundedRetryObserved);
    DOREPLIFETIME(UJumpReliabilityProbe, bGroundedRetryChecked);
    DOREPLIFETIME(UJumpReliabilityProbe, bGroundedRetryNoExtra);
}

void UJumpReliabilityProbe::InputEdge()
{
    ++LocalEdges;
    UE_LOG(LogTemp, Display, TEXT("JumpReliability sampled edge %d round %d at %.3f"), LocalEdges, Round, GetWorld()->GetTimeSeconds());
    if (Stage == 5 && !bBufferedEdge)
    {
        auto* Horse = CastChecked<AHorseRunner>(GetOwner());
        const auto* Move = CastChecked<URidingMovement>(Horse->GetCharacterMovement());
        bBufferedEdge = Move->IsFalling() && !Move->CanUseCoyoteJump();
        bBufferedJumpInactive = !Horse->bPressedJump;
        UE_LOG(LogTemp, Display, TEXT("JumpReliability buffered edge falling %d coyote %d jump already active %d velocity Z %.2f"),
               int(Move->IsFalling()), int(Move->CanUseCoyoteJump()), int(Horse->bPressedJump), Move->Velocity.Z);
    }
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
    const float OwnerGap = DivergentCeiling() ? DivergentOwnerGap() : 2.f;
    const FVector At = Horse->GetActorLocation() + FVector(0, 0, CollisionTop(*Horse) + OwnerGap + 5.f);
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    Ceiling = GetWorld()->SpawnActor<AJumpReliabilityCeiling>(AJumpReliabilityCeiling::StaticClass(), At, FRotator::ZeroRotator, Params);
    bServerCeilingVerified = HasClearanceFixture(*Horse);
    Horse->ForceNetUpdate();
    UE_LOG(LogTemp, Display, TEXT("JumpReliability armed ceiling %s at %s; server trace %d"), *GetNameSafe(Ceiling), *At.ToString(), int(bServerCeilingVerified));
}

void UJumpReliabilityProbe::ServerArmGroundedRetry_Implementation()
{
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    if (bGroundedRetryArmed || bServerFlight || !Horse->GetCharacterMovement()->IsMovingOnGround())
        return;
    RetryBaseTakeoffs = ServerTakeoffs;
    RetryBaseLandings = ServerLandings;
    bGroundedRetryObserved = false;
    bGroundedRetryArmed = true;
    Horse->ForceNetUpdate();
    UE_LOG(LogTemp, Display, TEXT("JumpReliability watching grounded flags after takeoffs %d landings %d"),
           RetryBaseTakeoffs, RetryBaseLandings);
}

void UJumpReliabilityProbe::ServerVerifyGroundedRetry_Implementation()
{
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    // Wait for subsequent simulated movement so the observed flagged move has
    // actually been processed and any extra takeoff has had time to register.
    if (!bGroundedRetryObserved || bGroundedRetryChecked || AuthorityMoveTime(*Horse) - RetryObservedMoveTime < .25)
        return;
    bGroundedRetryNoExtra = ServerTakeoffs == RetryBaseTakeoffs + 2 && ServerLandings == RetryBaseLandings + 2;
    bGroundedRetryChecked = true;
    Horse->ForceNetUpdate();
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
    const float Expected = DivergentCeiling() && !Horse.HasAuthority() ? DivergentOwnerGap() : 2.f;
    return FMath::Abs(FixtureClearance(Horse) - Expected) < 1.5f;
}

FString UJumpReliabilityProbe::State(AHorseRunner& Horse) const
{
    return FString::Printf(TEXT("round %d stage %d age %.3f edge %d/%d consumed %d/%d local takeoff %d/%d land %d/%d "
                                "server takeoff %d/%d land %d/%d air %.3f/%.3f replay transitions %d "
                                "corrections %d jump moves pending %d buffered edge %d inactive before request %d owner request %d consumed coyote %d "
                                "mode %d ceiling %d server trace %d owner gap %.2f expected %.2f retry watch %d observed %d checked %d no extra %d"),
        Round, Stage, StageTime, LocalEdges, BaseEdges, LocalConsumptions, BaseConsumptions,
        LocalTakeoffs, BaseLocalTakeoffs, LocalLandings, BaseLocalLandings,
        ServerTakeoffs, BaseServerTakeoffs, ServerLandings, BaseServerLandings, LocalAirTime, ServerAirTime,
        ReplayTransitions, CorrectionsObserved, CorrectionsWithJumpMove, int(bBufferedEdge), int(bBufferedJumpInactive), int(bBufferedRequest),
        int(bBufferedConsumedCoyote),
        int(Horse.GetCharacterMovement()->MovementMode), int(IsValid(Ceiling)),
        int(bServerCeilingVerified), FixtureClearance(Horse), DivergentCeiling() && !Horse.HasAuthority() ? DivergentOwnerGap() : 2.f,
        int(bGroundedRetryArmed), int(bGroundedRetryObserved), int(bGroundedRetryChecked), int(bGroundedRetryNoExtra));
}

void UJumpReliabilityProbe::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    if (Horse && Horse->IsLocallyControlled() && !Horse->HasAuthority())
    {
        const auto* Move = Horse->GetCharacterMovement();
        if (Move->HasPredictionData_Client())
            if (const auto* Data = Move->GetPredictionData_Client_Character(); Data && Data->bUpdatePosition)
            {
                ++CorrectionsObserved;
                bool bJumpMove = false;
                for (const auto& Saved : Data->SavedMoves)
                    if (Saved.IsValid() && (Saved->GetCompressedFlags() & FSavedMove_Character::FLAG_JumpPressed))
                        bJumpMove = true;
                CorrectionsWithJumpMove += bJumpMove;
                UE_LOG(LogTemp, Display, TEXT("JumpReliability received correction %d with %d saved moves, jump flag %d stage %d"),
                       CorrectionsObserved, Data->SavedMoves.Num(), int(bJumpMove), Stage);
            }
    }
    Super::TickComponent(Delta, Type, Tick);
    const auto* State = GetWorld()->GetGameState();
    if (GetNetMode() == NM_ListenServer && Horse && Horse->IsLocallyControlled() && State && State->PlayerArray.Num() >= 2)
    {
        Drive(*Horse, Delta);
        Elapsed += Delta;
    }
}

void UJumpReliabilityProbe::Drive(AHorseRunner& Self, float Delta)
{
    if (Stage == 7)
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
        BaseConsumptions = LocalConsumptions;
        BaseLocalTakeoffs = LocalTakeoffs;
        BaseLocalLandings = LocalLandings;
        BaseServerTakeoffs = ServerTakeoffs;
        BaseServerLandings = ServerLandings;
        bOwnerJumpRequest = false;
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
        if (LocalEdges > BaseEdges + 1 || LocalConsumptions > BaseConsumptions + 1 ||
            ServerTakeoffs > BaseServerTakeoffs + 1 || ServerLandings > BaseServerLandings + 1)
            return Fail(TEXT("duplicate input or jump: ") + State(Self));
        if (StageTime < 1.2f || !bReleased || !bOwnerJumpRequest || !Move->IsMovingOnGround() || LocalEdges != BaseEdges + 1 ||
            LocalConsumptions != BaseConsumptions + 1 ||
            ServerTakeoffs != BaseServerTakeoffs + 1 || ServerLandings != BaseServerLandings + 1)
            return;
        if (Round >= 4 && (ServerAirTime > .135f || ServerAirTime < 0 ||
                           !HasClearanceFixture(Self)))
            return Fail(TEXT("low ceiling did not produce an early landing: ") + State(Self));
        UE_LOG(LogTemp, Display, TEXT("JumpReliability round complete %s"), *State(Self));
        ++Round;
        StageTime = 0;
        if (Round == 6 && !bBufferedDone)
            Stage = 3;
        else if (Round == 7 && bBufferedDone)
        {
            if (FParse::Param(FCommandLine::Get(), TEXT("JumpReliabilityCorrections")) && !Self.HasAuthority() && !CorrectionsObserved)
                return Fail(TEXT("forced correction was not observed: ") + State(Self));
            Stage = 7;
            Pass(FString::Printf(TEXT("ordinary, low-ceiling and buffered input matched authoritative takeoffs; corrections %d replay transitions %d"),
                CorrectionsObserved, ReplayTransitions));
        }
        else
            Stage = 0;
    }
    else if (Stage == 3)
    {
        if (StageTime < .8f || !Move->IsMovingOnGround() || !HasClearanceFixture(Self))
            return;
        // Only a remote owner sends movement RPCs. Wait for authority to arm
        // the watch before either of the two buffered-round presses.
        if (FParse::Param(FCommandLine::Get(), TEXT("JumpReliabilityRequireGroundedRetry")) && !Self.HasAuthority() && !bGroundedRetryArmed)
        {
            if (Elapsed - LastRetryRequest > 1.f)
            {
                ServerArmGroundedRetry();
                LastRetryRequest = Elapsed;
            }
            return;
        }
        BaseEdges = LocalEdges;
        BaseConsumptions = LocalConsumptions;
        BaseLocalTakeoffs = LocalTakeoffs;
        BaseLocalLandings = LocalLandings;
        BaseServerTakeoffs = ServerTakeoffs;
        BaseServerLandings = ServerLandings;
        BufferedGroundZ = Self.GetActorLocation().Z;
        bStarterReleased = bBufferedEdge = bBufferedRequest = bBufferedJumpInactive = bBufferedConsumedCoyote = false;
        Key(IE_Pressed);
        StageTime = 0;
        Stage = 4;
        UE_LOG(LogTemp, Display, TEXT("JumpReliability starter press %s"), *State(Self));
    }
    else if (Stage == 4)
    {
        if (LocalEdges > BaseEdges + 1 || LocalConsumptions > BaseConsumptions + 1 ||
            ServerTakeoffs > BaseServerTakeoffs + 1 || ServerLandings > BaseServerLandings + 1)
            return Fail(TEXT("starter produced a duplicate: ") + State(Self));
        if (LocalEdges == BaseEdges + 1 && Move->IsFalling() && !bStarterReleased)
        {
            Key(IE_Released);
            bStarterReleased = true;
        }
        // Simulated input is sampled next frame. Under forced corrections
        // waiting for descent can put that sample after the server landing.
        const bool Ready = riding_probe::queueBufferPress(Self.HasAuthority(), DivergentCeiling(),
            FParse::Param(FCommandLine::Get(), TEXT("JumpReliabilityCorrections")), Move->Velocity.Z);
        if (bStarterReleased && Move->IsFalling() && Ready)
        {
            Key(IE_Pressed);
            Stage = 5;
            StageTime = 0;
            bReleased = false;
            UE_LOG(LogTemp, Display, TEXT("JumpReliability pre-landing buffered press %s Z %.2f"),
                   *State(Self), Self.GetActorLocation().Z - BufferedGroundZ);
        }
        else if (LocalEdges == BaseEdges + 1 && Move->IsMovingOnGround() && StageTime > .2f)
            return Fail(TEXT("starter landed before a buffered edge could be sampled: ") + State(Self));
    }
    else if (Stage == 5)
    {
        // The input-consumption delegate observes the actual actor branch;
        // movement corrections may change the mode before this component tick.
        if (bBufferedEdge && !Self.bPressedJump)
            bBufferedJumpInactive = true;
        if (!bReleased && LocalEdges >= BaseEdges + 2 && StageTime > .04f)
        {
            Key(IE_Released);
            bReleased = true;
        }
        if (LocalEdges > BaseEdges + 2 || LocalConsumptions > BaseConsumptions + 2 ||
            ServerTakeoffs > BaseServerTakeoffs + 2 || ServerLandings > BaseServerLandings + 2)
            return Fail(TEXT("buffered input produced an extra authoritative jump: ") + State(Self));
        if (LocalEdges == BaseEdges + 2 && !bBufferedEdge)
            return Fail(TEXT("second edge was not sampled while falling outside coyote time: ") + State(Self));
        if (StageTime < 1.2f || !bReleased || !bBufferedEdge || !bBufferedRequest || !Move->IsMovingOnGround() ||
            LocalEdges != BaseEdges + 2 || LocalConsumptions != BaseConsumptions + 2 ||
            ServerTakeoffs != BaseServerTakeoffs + 2 || ServerLandings != BaseServerLandings + 2)
            return;
        if (ServerAirTime > .135f || ServerAirTime < 0 || !HasClearanceFixture(Self))
            return Fail(TEXT("buffered takeoff did not land early under the ceiling: ") + State(Self));
        if (FParse::Param(FCommandLine::Get(), TEXT("JumpReliabilityRequireGroundedRetry")) && !Self.HasAuthority())
        {
            if (bGroundedRetryObserved && !bGroundedRetryChecked && Elapsed - LastRetryRequest > .5f)
            {
                ServerVerifyGroundedRetry();
                LastRetryRequest = Elapsed;
            }
            if (!bGroundedRetryArmed || !bGroundedRetryObserved || !bGroundedRetryChecked)
                return; // The outer 45-second deadline fails if evidence never arrives.
            if (!bGroundedRetryNoExtra)
                return Fail(TEXT("grounded jump flag caused an extra authoritative takeoff: ") + State(Self));
        }
        UE_LOG(LogTemp, Display, TEXT("JumpReliability buffered jump complete %s"), *State(Self));
        bBufferedDone = true;
        Stage = 0;
        StageTime = 0;
    }
}
