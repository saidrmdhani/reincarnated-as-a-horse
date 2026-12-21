#include "Features/PaddockExpression/PaddockKickNudgeProbe.h"
#include "Features/PaddockExpression/PaddockExpression.h"
#include "Features/PaddockField/PaddockField.h"
#include "Features/PaddockFlop/PaddockFlop.h"
#include "Features/PaddockMouth/PaddockControls.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "InputKeyEventArgs.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "UnrealClient.h"

void UPaddockKickNudgeProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UPaddockKickNudgeProbe, Lane);
    DOREPLIFETIME(UPaddockKickNudgeProbe, Start);
    DOREPLIFETIME(UPaddockKickNudgeProbe, bServerSawNudge);
    DOREPLIFETIME(UPaddockKickNudgeProbe, bProtected);
    DOREPLIFETIME(UPaddockKickNudgeProbe, bExpired);
    DOREPLIFETIME(UPaddockKickNudgeProbe, ViewStart);
}

void UPaddockKickNudgeProbe::Ready_Implementation(bool bWithView)
{
    bReady = true;
    bWantsView = bWithView;
    TArray<AHorseRunner*> Horses;
    bool bView = false;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
    {
        auto* Probe = It->FindComponentByClass<UPaddockKickNudgeProbe>();
        if (!Probe || !Probe->bReady || Probe->Start || !It->GetPlayerState())
            return;
        bView |= Probe->bWantsView;
        Horses.Add(*It);
    }
    if (Horses.Num() != 2)
        return;
    Horses.Sort([](const AHorseRunner& A, const AHorseRunner& B)
    {
        return A.GetPlayerState()->GetPlayerId() < B.GetPlayerState()->GetPlayerId();
    });
    for (int32 Index = 0; Index < 2; ++Index)
    {
        AHorseRunner& Horse = *Horses[Index];
        auto* Probe = Horse.FindComponentByClass<UPaddockKickNudgeProbe>();
        const double X = Index * 240.;
        const bool bField = bView && GetWorld()->GetSubsystem<UPaddockFieldFeature>();
        const double Z = bField ? UPaddockFieldFeature::GroundZ(*GetWorld(), X, 0) + Horse.GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 4 : 90.15;
        Horse.GetCharacterMovement()->StopMovementImmediately();
        Horse.SetActorLocationAndRotation(FVector(X, 0, Z), FRotator::ZeroRotator,
                                          false, nullptr, ETeleportType::TeleportPhysics);
        Probe->Lane = Index;
        Probe->Start = GetWorld()->GetTimeSeconds() + 4;
        Horse.ForceNetUpdate();
    }
}

void UPaddockKickNudgeProbe::CheckProtection_Implementation()
{
    auto* Kicker = CastChecked<AHorseRunner>(GetOwner());
    if (Lane != 1)
        return;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
    {
        auto* Probe = It->FindComponentByClass<UPaddockKickNudgeProbe>();
        auto* Body = It->FindComponentByClass<UPaddockFlop>();
        if (Probe && Probe->Lane == 0 && Probe->bServerSawNudge && Body)
        {
            bProtected = !Body->TryNudge(Kicker, -FVector::ForwardVector);
            Kicker->ForceNetUpdate();
        }
    }
}

void UPaddockKickNudgeProbe::CheckExpiry_Implementation()
{
    auto* Kicker = CastChecked<AHorseRunner>(GetOwner());
    if (Lane != 1 || !bProtected)
        return;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
    {
        auto* Probe = It->FindComponentByClass<UPaddockKickNudgeProbe>();
        auto* Body = It->FindComponentByClass<UPaddockFlop>();
        if (Probe && Probe->Lane == 0 && Body)
        {
            bExpired = Body->TryNudge(Kicker, -FVector::ForwardVector);
            Kicker->ForceNetUpdate();
        }
    }
}

void UPaddockKickNudgeProbe::ReadyForView_Implementation()
{
    bViewReady = true;
    TArray<AHorseRunner*> Horses;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
    {
        auto* Probe = It->FindComponentByClass<UPaddockKickNudgeProbe>();
        if (!Probe || !Probe->bViewReady || Probe->ViewStart || Probe->Lane == INDEX_NONE)
            return;
        Horses.Add(*It);
    }
    if (Horses.Num() != 2)
        return;
    const double When = GetWorld()->GetTimeSeconds() + 4.;
    const bool bField = GetWorld()->GetSubsystem<UPaddockFieldFeature>() != nullptr;
    for (AHorseRunner* Horse : Horses)
    {
        auto* Probe = Horse->FindComponentByClass<UPaddockKickNudgeProbe>();
        const double X = Probe->Lane * 240.;
        const double Z = bField ? UPaddockFieldFeature::GroundZ(*GetWorld(), X, 0) + Horse->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 4 : 90.15;
        Horse->GetCharacterMovement()->ClearAccumulatedForces();
        Horse->GetCharacterMovement()->StopMovementImmediately();
        Horse->SetActorLocationAndRotation(FVector(X, 0, Z), FRotator::ZeroRotator,
                                           false, nullptr, ETeleportType::TeleportPhysics);
        Probe->ViewStart = When;
        Horse->ForceNetUpdate();
    }
}

void UPaddockKickNudgeProbe::CaptureView(AHorseRunner& Self)
{
    if (!bViewSent)
    {
        bViewSent = true;
        ReadyForView();
    }
    if (!ViewStart)
        return;
    auto* PC = CastChecked<APlayerController>(Self.GetController());
    const double Time = GetWorld()->GetGameState()->GetServerWorldTimeSeconds() - ViewStart;
    // Use the existing gameplay views at a slight angle so both horses are readable.
    Self.RidingInput.View = Lane == 1 ? FRidingInput::EView::Front : FRidingInput::EView::Chase;
    Self.RidingInput.Orbit = 25;
    if (Lane == 1)
    {
        Self.RidingInput.Facing = true;
        PC->SetControlRotation(FRotator::ZeroRotator);
        const FKey Key = PaddockControls::Current().Get(PaddockControls::EAction::Kick);
        if (!bViewPressed && Time > .2)
        {
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Pressed, 1));
            bViewPressed = true;
        }
        if (!bViewReleased && Time > .35)
        {
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Released, 0));
            bViewReleased = true;
        }
    }
    // Kick contact occurs .36 seconds after the input. Capture after assertions
    // and after contact; screenshot readback may stall the rendered client.
    if (!bViewCaptured && Time > .74 && FApp::CanEverRender())
    {
        bViewCaptured = true;
        const FString Dir = FPaths::ProjectDir() / TEXT("ValidationCaptures/Local/KickNudge");
        IFileManager::Get().MakeDirectory(*Dir, true);
        const FString Name = FString::Printf(TEXT("ReactionLane%d.png"), Lane);
        FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(Dir / Name), true, true);
    }
}

void UPaddockKickNudgeProbe::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    if (!Horse)
        return;
    if (Horse->HasAuthority() && Lane == 0 && Start && !bServerSawNudge && Horse->GetActorLocation().X < -3)
    {
        bServerSawNudge = true;
        Horse->ForceNetUpdate();
    }
    const auto* State = GetWorld()->GetGameState();
    if (GetNetMode() == NM_ListenServer && Horse->IsLocallyControlled() && State && State->PlayerArray.Num() >= 2)
    {
        Drive(*Horse, Delta);
        Elapsed += Delta;
    }
}

void UPaddockKickNudgeProbe::Drive(AHorseRunner& Self, float Delta)
{
    if (bDone)
    {
        if (FParse::Param(FCommandLine::Get(), TEXT("KickNudgeView")))
            CaptureView(Self);
        return;
    }
    if (Elapsed > 20)
        return Fail(FString::Printf(TEXT("nudge timed out lane %d, client %d, protection %d"), Lane, bClientSawNudge, bProtected));
    if (!bSent)
    {
        bSent = true;
        Ready(FParse::Param(FCommandLine::Get(), TEXT("KickNudgeView")));
    }
    if (!Start || Lane == INDEX_NONE)
        return;
    AHorseRunner* Target = nullptr;
    UPaddockKickNudgeProbe* TargetProbe = nullptr;
    UPaddockKickNudgeProbe* KickerProbe = nullptr;
    UPaddockExpressionComponent* KickerExpression = nullptr;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        if (auto* Probe = It->FindComponentByClass<UPaddockKickNudgeProbe>())
        {
            if (Probe->Lane == 0) { Target = *It; TargetProbe = Probe; }
            if (Probe->Lane == 1)
            {
                KickerProbe = Probe;
                KickerExpression = It->FindComponentByClass<UPaddockExpressionComponent>();
            }
        }
    if (!Target || !TargetProbe || !KickerProbe || !KickerExpression)
        return;
    if (KickerExpression->ContactsHeard() > 1 || (KickerExpression->ContactsHeard() && !KickerExpression->HitsHeard()))
        return Fail(TEXT("kick contact event duplicated or reported a miss"));
    const double Time = GetWorld()->GetGameState()->GetServerWorldTimeSeconds() - Start;
    if (Time < 0)
    {
        if (Lane == 1)
        {
            Self.RidingInput.Facing = true;
            Self.GetController()->SetControlRotation(FRotator::ZeroRotator);
        }
        return;
    }
    bClientSawNudge |= Target->GetActorLocation().X < -3;
    if (Lane == 1)
    {
        auto* PC = CastChecked<APlayerController>(Self.GetController());
        const FKey Key = PaddockControls::Current().Get(PaddockControls::EAction::Kick);
        if (!bPressed && Time > .2)
        {
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Pressed, 1));
            bPressed = true;
        }
        if (!bReleased && Time > .35)
        {
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Released, 0));
            bReleased = true;
        }
        if (!bChecked && TargetProbe->bServerSawNudge)
        {
            bChecked = true;
            CheckProtection();
        }
        if (!bExpiryChecked && bProtected && Time > 3.2)
        {
            bExpiryChecked = true;
            CheckExpiry();
        }
    }
    if (Lane == 0 && Time > 2 && Time < 2.6)
        Self.AddMovementInput(FVector::RightVector);
    if (Time > 3.2 && bClientSawNudge && TargetProbe->bServerSawNudge && KickerProbe->bProtected && KickerProbe->bExpired &&
        Target->GetActorLocation().Y > 20 && KickerExpression->ContactsHeard() == 1 && KickerExpression->HitsHeard() == 1)
    {
        bDone = true;
        Pass(TEXT("kick contact reached both clients once; rider moved, resisted a repeat, and rode away"));
    }
}
