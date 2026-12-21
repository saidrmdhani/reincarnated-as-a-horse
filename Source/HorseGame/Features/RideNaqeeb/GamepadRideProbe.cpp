#include "Features/RideNaqeeb/GamepadRideProbe.h"
#include "Features/GameFeelFeedback/GameFeelFeedback.h"
#include "Features/SpinJump/SpinJump.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Pasture.h"
#include "UnrealClient.h"

void UGamepadRideProbe::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(DeltaTime, TickType, Tick);
    if (GetNetMode() != NM_ListenServer)
        return;
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    const auto* State = GetWorld()->GetGameState();
    if (!Horse || !State || State->PlayerArray.Num() < 2)
        return;
    if (Horse->IsLocallyControlled())
        Drive(*Horse, DeltaTime);
    else
        Watch(*Horse, DeltaTime);
    Elapsed += DeltaTime;
}

void UGamepadRideProbe::Drive(AHorseRunner& Self, float Dt)
{
    if (FParse::Param(FCommandLine::Get(), TEXT("ExpectInvertedStick")) && !FRidingInput::InvertStickLook())
        return Fail(TEXT("the inverted stick setting did not load"));
    auto* PC = CastChecked<APlayerController>(Self.GetController());
    const auto Edge = [&](float At) { return Elapsed < At && Elapsed + Dt >= At; };
    const bool CheckRumble = FParse::Param(FCommandLine::Get(), TEXT("CheckRumble"));
    const bool RumbleOff = FParse::Param(FCommandLine::Get(), TEXT("CheckRumbleOff"));
    auto* Feedback = Self.FindComponentByClass<UGameFeelFeedback>();
    if ((CheckRumble || RumbleOff) && !Feedback)
        return Fail(TEXT("local feedback component missing"));
    if (RumbleOff && GameFeelFeedback::Strength() != 0)
        return Fail(TEXT("zero vibration setting did not load"));
    if ((CheckRumble || RumbleOff) && Feedback)
    {
        if (Elapsed < 5.3f)
            bLandingPulse |= Feedback->PulseCount() > 0;
        if (Edge(5.46f))
        {
            Feedback->KickContact();
            bImpactPulse = Feedback->HasPulse();
        }
        // Check before the 100 ms impact pulse would have expired naturally.
        if (Elapsed > 5.5f && Elapsed < 5.56f)
            bPulseStopped |= !Feedback->HasPulse();
        if (Edge(6.9f))
        {
            const uint32 Before = Feedback->PulseCount();
            Feedback->KickContact();
            bKeyboardSilent = !Self.RidingInput.Gamepad && Feedback->PulseCount() == Before && !Feedback->HasPulse();
        }
    }
    const bool bCaptureGamepadViews = FParse::Param(FCommandLine::Get(), TEXT("GamepadViews"));
    if (bCaptureGamepadViews && FApp::CanEverRender())
    {
        const auto Capture = [&](float At, const TCHAR* Name)
        {
            if (Edge(At))
            {
                const FString Dir = FPaths::ProjectDir() / TEXT("ValidationCaptures/Local/GamepadRide");
                IFileManager::Get().MakeDirectory(*Dir, true);
                FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(Dir / Name), true, true);
            }
        };
        // Screenshot readback can stall a frame. Capture after the assertions,
        // leaving enough time between each shot and the next scripted input.
        Capture(8.6f, TEXT("Ride"));
        Capture(9.9f, TEXT("Jump"));
        Capture(12.2f, TEXT("Look"));
        Capture(13.4f, TEXT("Eyes"));
    }
    const auto Key = [PC](FKey K, EInputEvent Event) {
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(K, Event, Event == IE_Pressed ? 1 : 0));
    };
    const auto Hold = [&](FKey K, float At, float Until) {
        if (Edge(At)) Key(K, IE_Pressed);
        if (Edge(Until)) Key(K, IE_Released);
    };
    const auto Axis = [PC](FKey K, float Value) {
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(K, IE_Axis, Value, 1));
    };

    if (!bDriftStarted && Elapsed > .4f && Self.GetCharacterMovement()->IsMovingOnGround())
    {
        DriftStart = Self.GetActorLocation();
        bDriftStarted = true;
    }
    if (bDriftStarted && DriftDistance < 0 && Elapsed > 1.1f)
        DriftDistance = FVector::Dist2D(DriftStart, Self.GetActorLocation());
    const bool Drift = Elapsed < 1.1f;
    const bool Riding = (Elapsed >= 2.f && Elapsed < 5.2f) || (bCaptureGamepadViews && Elapsed >= 8.f && Elapsed < 14.f);
    const bool Menu = Elapsed >= 5.5f && Elapsed < 6.3f;
    const float DriftAxis = FRidingInput::StickDeadZone() * .4f;
    Axis(EKeys::Gamepad_LeftX, Drift ? DriftAxis : 0.f);
    Axis(EKeys::Gamepad_LeftY, Drift ? DriftAxis : Riding || Menu ? 1.f : 0.f);
    Axis(EKeys::Gamepad_RightX, (Elapsed >= 4.3f && Elapsed < 5.f) || Menu ? 1.f :
        Elapsed >= 7.2f && Elapsed < 7.7f ? .7f : bCaptureGamepadViews && Elapsed >= 11.2f && Elapsed < 11.8f ? -.5f : 0.f);
    Axis(EKeys::Gamepad_RightY, Elapsed >= 4.3f && Elapsed < 5.f ? .4f :
        bCaptureGamepadViews && Elapsed >= 11.2f && Elapsed < 11.8f ? -.4f : 0.f);

    Hold(EKeys::Gamepad_DPad_Up, 1.25f, 1.33f);
    Hold(EKeys::Gamepad_DPad_Up, 1.45f, 1.53f);
    Hold(EKeys::Gamepad_DPad_Up, 1.65f, 1.73f);
    Hold(EKeys::Gamepad_DPad_Down, 1.8f, 1.87f);
    Hold(EKeys::Gamepad_DPad_Up, 1.95f, 2.03f);
    const FKey JumpKey = FParse::Param(FCommandLine::Get(), TEXT("ProbeKeyboardJump")) ? EKeys::SpaceBar : EKeys::Gamepad_FaceButton_Bottom;
    Hold(JumpKey, 2.65f, 2.73f);
    Hold(JumpKey, 2.85f, 2.93f);
    Hold(EKeys::Gamepad_RightThumbstick, 5.2f, 5.3f);
    Hold(JumpKey, 5.75f, 5.85f);
    Hold(EKeys::W, 6.5f, 7.8f);
    if (bCaptureGamepadViews)
    {
        Hold(EKeys::Gamepad_RightThumbstick, 8.05f, 8.12f);
        Hold(EKeys::Gamepad_RightThumbstick, 8.25f, 8.32f);
        Hold(JumpKey, 9.4f, 9.48f);
        Hold(JumpKey, 9.6f, 9.68f);
        Hold(EKeys::Gamepad_RightThumbstick, 13.f, 13.08f);
    }

    if (!bRideStarted && Elapsed > 2.f)
    {
        RideStart = Self.GetActorLocation();
        InitialYaw = PC->GetControlRotation().Yaw;
        InitialPitch = Self.RidingInput.Pitch;
        bRideStarted = true;
    }
    if (Edge(5.5f))
    {
        PC->bShowMouseCursor = true;
        MenuYaw = PC->GetControlRotation().Yaw;
        MenuPitch = Self.RidingInput.Pitch;
    }
    if (Edge(6.3f))
    {
        bMenuBlocked = FMath::Abs(FRotator::NormalizeAxis(PC->GetControlRotation().Yaw - MenuYaw)) < 1.f &&
                       FMath::Abs(Self.RidingInput.Pitch - MenuPitch) < 1.f &&
                       Self.GetCharacterMovement()->IsMovingOnGround();
        PC->bShowMouseCursor = false;
    }
    bLowered |= Elapsed > 1.87f && Elapsed < 1.95f && Self.Gait == EHorseGait::Canter;
    bGallop |= Elapsed > 2.2f && Self.Gait == EHorseGait::Gallop && Self.GetVelocity().Size2D() > 500;
    bJump |= Elapsed > 2.6f && Self.GetVelocity().Z > 100;
    if (auto* Spin = Self.FindComponentByClass<USpinJump>())
        bSpin |= Spin->HeadAngle() > 100;
    bPitch |= Elapsed > 4.8f && (Self.RidingInput.Pitch - InitialPitch) * (FRidingInput::InvertStickLook() ? -1.f : 1.f) > 3.f;
    bView |= Elapsed > 5.35f && Self.RidingInput.View == FRidingInput::EView::Eyes;
    bKeyboard |= Elapsed > 6.65f && Elapsed < 7.2f && !Self.RidingInput.Gamepad;
    bMixed |= Elapsed > 7.6f && Elapsed < 7.7f && Self.RidingInput.Gamepad && Self.GetVelocity().Size2D() > 100;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        if (*It != &Self)
        {
            if (const auto* OtherFeedback = It->FindComponentByClass<UGameFeelFeedback>())
                bPeerSilent &= OtherFeedback->PulseCount() == 0 && !OtherFeedback->HasPulse();
            else if (CheckRumble || RumbleOff)
                bPeerSilent = false;
            bPeerRide |= It->GetVelocity().Size2D() > 500 && It->Gait == EHorseGait::Gallop;
            bPeerJump |= It->GetVelocity().Z > 100;
            if (const auto* Spin = It->FindComponentByClass<USpinJump>())
                bPeerSpin |= Spin->HeadAngle() > 100;
        }
    const float Turn = FMath::Abs(FRotator::NormalizeAxis(PC->GetControlRotation().Yaw - InitialYaw));
    if (Elapsed > 8.f && bDriftStarted && DriftDistance >= 0 && DriftDistance < 2 && bRideStarted &&
        FVector::Dist2D(RideStart, Self.GetActorLocation()) > 400 && bLowered && bGallop && bJump && bSpin && bPeerRide &&
        bPeerJump && bPeerSpin && Turn > 40 && bPitch && bView && bMenuBlocked && bKeyboard && bMixed &&
        (!CheckRumble || (bLandingPulse && bImpactPulse && bPulseStopped && bPeerSilent && bKeyboardSilent)) &&
        (!RumbleOff || (!bLandingPulse && !bImpactPulse && bPulseStopped && bPeerSilent && bKeyboardSilent && Feedback->PulseCount() == 0)))
        Pass(TEXT("dead zone, analog riding, jump and spin, peer feedback, look, view, menu suppression and mixed input"));
    else if (Elapsed > 15.f)
        Fail(FString::Printf(TEXT("drift %.1f ride %.0f gait %d/%d jump %d spin %d peer %d/%d/%d turn %.1f pitch %d view %d menu %d keyboard %d mixed %d rumble %d/%d/%d silent %d/%d pulses %u"),
            DriftDistance, FVector::Dist2D(RideStart, Self.GetActorLocation()), bLowered, bGallop, bJump, bSpin, bPeerRide,
            bPeerJump, bPeerSpin, Turn, bPitch, bView, bMenuBlocked, bKeyboard, bMixed, bLandingPulse, bImpactPulse,
            bPulseStopped, bPeerSilent, bKeyboardSilent, Feedback ? Feedback->PulseCount() : 0));
}
