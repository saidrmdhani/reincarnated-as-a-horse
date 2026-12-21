#include "Features/PaddockExpression/PaddockExpressionProbe.h"
#include "Features/PaddockExpression/PaddockExpression.h"
#include "Features/PaddockMouth/PaddockControls.h"
#include "Features/Neigh/Neigh.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Pasture.h"

void UPaddockExpressionProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    auto* Actions = Self.FindComponentByClass<UPaddockExpressionComponent>();
    if (!Actions)
        return;
    if (Start < 0)
    {
        for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
            if (*It != &Self && It->FindComponentByClass<UPaddockExpressionComponent>())
                Start = Elapsed;
        return;
    }
    const float T = Elapsed - Start;
    const bool Gamepad = FParse::Param(FCommandLine::Get(), TEXT("PaddockGamepad"));
    const bool Remapped = FParse::Param(FCommandLine::Get(), TEXT("PaddockRemap"));
    if (Gamepad || Remapped)
    {
        using PaddockControls::EAction;
        const auto& Keys = PaddockControls::Current();
        if (Remapped && (Keys.Get(EAction::Call) != EKeys::Seven || Keys.Get(EAction::LookLeft) != EKeys::Five ||
                         Keys.Get(EAction::LookRight) != EKeys::Six))
            return Fail(TEXT("remapped call and gaze keys did not load"));
        const FKey RightKey = Gamepad ? EKeys::Gamepad_RightTrigger : Keys.Get(EAction::LookRight);
        const FKey LeftKey = Gamepad ? EKeys::Gamepad_LeftTrigger : Keys.Get(EAction::LookLeft);
        const FKey Call = Gamepad ? EKeys::Gamepad_LeftShoulder : Keys.Get(EAction::Call);
        auto* PC = CastChecked<APlayerController>(Self.GetController());
        const auto Key = [PC](FKey K, EInputEvent E)
        {
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(K, E, E == IE_Pressed ? 1 : 0));
        };
        if (Remapped && T > .2f && !bLegacyPressed)
        {
            Key(EKeys::N, IE_Pressed);
            bLegacyPressed = true;
        }
        if (Remapped && T > .4f && !bLegacyReleased)
        {
            const auto* GeneralCall = Self.FindComponentByClass<UNeighCall>();
            if (!GeneralCall || GeneralCall->IsHolding())
                return Fail(TEXT("old N key triggered the general call during Paddock remapping"));
            Key(EKeys::N, IE_Released);
            bLegacyReleased = true;
        }
        if (Stage == 0 && T > .75f)
        {
            Key(RightKey, IE_Pressed);
            Key(Call, IE_Pressed);
            ++Stage;
        }
        else if (Stage == 1 && T > 1.45f)
        {
            PC->bShowMouseCursor = true; // Opening a menu cancels the held breath.
            ++Stage;
        }
        else if (Stage == 2 && T > 1.7f)
        {
            Key(Call, IE_Released);
            Key(RightKey, IE_Released);
            PC->bShowMouseCursor = false;
            Key(LeftKey, IE_Pressed);
            ++Stage;
        }
        else if (Stage == 3 && T > 2.5f)
        {
            Key(Call, IE_Pressed);
            ++Stage;
        }
        else if (Stage == 4 && T > 2.62f)
        {
            Key(Call, IE_Released);
            ++Stage;
        }
        else if (Stage == 5 && T > 3.f)
        {
            Key(LeftKey, IE_Released);
            ++Stage;
        }
        else if (Stage == 6 && T > 3.5f)
        {
            Key(Call, IE_Pressed);
            ++Stage;
        }
        else if (Stage == 7 && T > 4.75f)
        {
            Key(Call, IE_Released);
            ++Stage;
        }
        else if (Stage == 8 && T > 4.87f)
        {
            Key(Call, IE_Pressed); // Cooldown rejects a repeat.
            ++Stage;
        }
        else if (Stage == 9 && T > 5.f)
        {
            Key(Call, IE_Released);
            ++Stage;
        }
        return;
    }
    if (Stage == 0 && T > .75f)
    {
        Actions->SetGaze(120);
        Actions->BeginCall();
        ++Stage;
    }
    else if (Stage == 1 && T > 1.6f)
    {
        Actions->CancelCall();
        Actions->SetGaze(-120);
        ++Stage;
    }
    else if (Stage == 2 && T > 2.5f)
    {
        Actions->BeginCall();
        Actions->FinishCall();
        Actions->SetGaze(0);
        ++Stage;
    }
    else if (Stage == 3 && T > 3.5f)
    {
        Actions->BeginCall();
        ++Stage;
    }
    else if (Stage == 4 && T > 4.75f)
    {
        Actions->FinishCall();
        Actions->BeginCall(); // A repeat arriving during cooldown may not sound.
        Actions->FinishCall();
        ++Stage;
    }
}

void UPaddockExpressionProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    const auto* Actions = Peer.FindComponentByClass<UPaddockExpressionComponent>();
    if (!Actions)
    {
        if (Elapsed > 15)
            Fail(TEXT("Missing PaddockExpression"));
        return;
    }
    Right |= Actions->GazeSide() == 1;
    Left |= Actions->GazeSide() == -1;
    Held |= Actions->Calling() && Actions->CallsHeard() == 0;
    Cancelled |= Held && !Actions->Calling() && Actions->CallsHeard() == 0;
    ShortCall |= Actions->CallsHeard() == 1 && Actions->LastStrength() < .1f;
    if (Actions->CallsHeard() > 2)
        Fail(TEXT("Cancelled or repeated call sounded"));
    if (Right && Left && Cancelled && ShortCall && Actions->GazeSide() == 0 && !Actions->Calling() &&
        Actions->CallsHeard() == 2 && Actions->LastStrength() > .95f)
        Pass(TEXT("Observed both gaze limits, release, cancelled breath, tap and sustained neigh"));
    if (Elapsed > 18)
        Fail(FString::Printf(TEXT("Gaze %d/%d, cancelled %d, tap %d, calls %u, strength %.2f"),
                             int(Right), int(Left), int(Cancelled), int(ShortCall), Actions->CallsHeard(), Actions->LastStrength()));
}
