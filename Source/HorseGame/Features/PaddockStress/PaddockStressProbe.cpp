#include "Features/PaddockStress/PaddockStressProbe.h"
#include "Features/BiomeRecipes/BiomeRecipesActor.h"
#include "Features/GameFeelFeedback/GameFeelFeedback.h"
#include "Features/PaddockField/PaddockField.h"
#include "Features/PaddockExpression/PaddockExpression.h"
#include "Features/PaddockFlop/PaddockFlop.h"
#include "Features/PaddockMouth/PaddockMouth.h"
#include "Features/PaddockToys/PaddockToys.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "Misc/App.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "UnrealClient.h"

void UPaddockStressProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UPaddockStressProbe, Lane);
    DOREPLIFETIME(UPaddockStressProbe, Start);
}

void UPaddockStressProbe::Ready_Implementation()
{
    bReady = true;
    TArray<AHorseRunner*> Group;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
    {
        auto* Probe = It->FindComponentByClass<UPaddockStressProbe>();
        if (!Probe || !Probe->bReady || Probe->Start || !It->GetPlayerState())
            return;
        Group.Add(*It);
    }
    if (Group.Num() != 4)
        return;
    Group.Sort([](const AHorseRunner& A, const AHorseRunner& B)
    {
        return A.GetPlayerState()->GetPlayerId() < B.GetPlayerState()->GetPlayerId();
    });
    const FVector2D Grid[] = {{-230,-800}, {-1570,0}, {-280,0}, {-505,0}};
    for (int32 I = 0; I < 4; ++I)
    {
        AHorseRunner& Pony = *Group[I];
        auto* Probe = Pony.FindComponentByClass<UPaddockStressProbe>();
        const auto XY = Grid[I];
        const double Z = UPaddockFieldFeature::GroundZ(*GetWorld(), XY.X, XY.Y) + Pony.GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 4;
        Pony.SetActorLocationAndRotation(FVector(XY.X, XY.Y, Z), FRotator(0, I ? 0 : 180, 0), false, nullptr, ETeleportType::TeleportPhysics);
        Probe->Lane = I;
        Probe->Start = GetWorld()->GetTimeSeconds() + 4;
        Pony.ForceNetUpdate();
    }
}

void UPaddockStressProbe::Drive(AHorseRunner& Self, float Delta)
{
    if (bDone)
        return;
    auto* Grip = Self.FindComponentByClass<UPaddockMouth>();
    auto* Body = Self.FindComponentByClass<UPaddockFlop>();
    auto* Voice = Self.FindComponentByClass<UPaddockExpressionComponent>();
    const auto* Cover = ABiomeRecipes::Find(GetWorld());
    if (!Grip || !Body || !Voice || !Cover || !Cover->IsBuilt() || !Cover->AuthorityDigest())
        return;
    if (Cover->AuthorityDigest() != Cover->SolidDigest())
        return Fail(TEXT("meadow solids disagree"));
    TSet<int32> Ids;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
    {
        if (!It->GetPlayerState())
            return;
        Ids.Add(It->GetPlayerState()->GetPlayerId());
    }
    if (Ids.Num() != 4)
        return;
    int32 Carts = 0, Planks = 0, Total = 0;
    TSet<int32> Bales;
    for (TActorIterator<APaddockToy> It(GetWorld()); It; ++It)
    {
        ++Total;
        Carts += It->Kind == EPaddockToy::Cart;
        Planks += It->Kind == EPaddockToy::Plank;
        if (It->Kind == EPaddockToy::Bale)
            Bales.Add(It->Number);
    }
    if (Total < 7)
        return;
    if (Total != 7 || Carts != 1 || Planks != 1 || Bales.Num() != 5)
        return Fail(TEXT("wrong toy inventory"));
    if (FParse::Param(FCommandLine::Get(), TEXT("PaddockLate")))
    {
        if (Elapsed > 2 && !Grip->Held() && !Body->IsDown() && !Grip->Voting())
        {
            bDone = true;
            Pass(TEXT("replacement sees four riders, fresh controls and all seven toys"));
        }
        return;
    }
    if (!bSent)
    {
        bSent = true;
        Ready();
    }
    if (!Start || Lane == INDEX_NONE)
        return;
    const double Time = GetWorld()->GetGameState()->GetServerWorldTimeSeconds() - Start;
    if (Time < 0)
    {
        Self.RidingInput.Facing = true;
        Self.GetController()->SetControlRotation(FRotator(0, Lane == 0 ? 180 : 0, 0));
        return;
    }
    if (!bAnnounced)
    {
        bAnnounced = true;
        UE_LOG(LogTemp, Display, TEXT("PaddockStress begin"));
        CSV_EVENT_GLOBAL(TEXT("PaddockLive"));
    }
    auto Cross = [&](double At) { return Previous < At && Time >= At; };
    const bool Gamepad = FParse::Param(FCommandLine::Get(), TEXT("PaddockGamepad"));
    const bool CheckRumble = Gamepad && FParse::Param(FCommandLine::Get(), TEXT("CheckRumble"));
    auto* PC = CastChecked<APlayerController>(Self.GetController());
    auto Key = [&](FKey K, EInputEvent E)
    {
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(K, E, E == IE_Pressed ? 1 : 0));
    };
    auto Hold = [&](FKey K, double From, double Until)
    {
        if (Cross(From)) Key(K, IE_Pressed);
        if (Cross(Until)) Key(K, IE_Released);
    };
    auto Tap = [&](FKey K, double At) { Hold(K, At, At + .12); };
    auto Modified = [&](FKey K, double At)
    {
        Hold(EKeys::Gamepad_Special_Left, At - .15, At + .3);
        Tap(K, At);
    };
    if (Gamepad)
        Hold(Lane % 2 ? EKeys::Gamepad_RightTrigger : EKeys::Gamepad_LeftTrigger, .2, 1.3);
    else if (Cross(.2))
        Voice->SetGaze(Lane % 2 ? 1 : -1);
    if (!Gamepad && Cross(1.3))
        Voice->SetGaze(0);
    if (Lane < 2)
    {
        if (Gamepad)
            Tap(EKeys::Gamepad_FaceButton_Left, .65);
        else if (Cross(.65))
            Grip->Bite();
        bGrip |= Grip->Held() != nullptr;
        if (Time > 1.5 && Time < (Lane ? 3.6 : 6.))
        {
            Self.RequestGait(EHorseGait::Walk);
            Self.AddMovementInput(FVector::ForwardVector);
        }
        if (Gamepad)
            Hold(EKeys::Gamepad_LeftShoulder, Lane ? 2. : 5., Lane ? 3. : 6.);
        else if (Cross(Lane ? 2. : 5.))
            Voice->BeginCall();
        if (!Gamepad && Cross(Lane ? 3. : 6.))
            Voice->FinishCall();
        if (Time > 6.6 && Time < 8. && Voice->CallsHeard() == 1)
            bDropped |= bGrip && !Grip->Held();
    }
    else
    {
        if (Lane == 3)
        {
            if (Gamepad) Tap(EKeys::Gamepad_DPad_Right, .6);
            else if (Cross(.6)) Body->RequestLaunch();
        }
        if (Lane == 2)
        {
            if (CheckRumble)
            {
                const auto* Feedback = Self.FindComponentByClass<UGameFeelFeedback>();
                if (!Feedback)
                    return Fail(TEXT("local feedback component missing"));
                if (Time > 1.2 && Time < 1.6 && !bPulseBaseline)
                {
                    BeforeKick = Feedback->PulseCount();
                    bPulseBaseline = true;
                }
                if (Time > 1.6 && Time < 3.5 && bPulseBaseline)
                    bKickPulse |= Feedback->PulseCount() > BeforeKick;
            }
            if (Gamepad) Tap(EKeys::Gamepad_FaceButton_Top, 1.6);
            else if (Cross(1.6)) Voice->Kick();
        }
        if (Lane == 3 && Body->IsDown() && Self.GetActorLocation().Z > 140)
            bLaunched = true;
        if (Lane == 3)
        {
            if (Gamepad) Tap(EKeys::Gamepad_RightShoulder, 4.1);
            else if (Cross(4.1)) Body->RequestFlop();
        }
        if (Lane == 2)
        {
            if (Gamepad) Tap(EKeys::Gamepad_FaceButton_Left, 3.6);
            else if (Cross(3.6)) Grip->Bite(); // Nothing offered in front.
        }
        if (Lane == 2 && Cross(4.6) && Grip->Held())
            return Fail(TEXT("unoffered grip accepted"));
        if (Gamepad)
            Modified(EKeys::Gamepad_DPad_Left, 6.1);
        else if (Cross(6.1))
            Grip->Rescue(false);
    }
    if (Lane == 0)
    {
        if (Gamepad) Modified(EKeys::Gamepad_DPad_Up, 7.);
        else if (Cross(7.)) Grip->Vote(true);
    }
    bSawVote |= Grip->Voting();
    if (Lane == 1)
    {
        if (Gamepad) Modified(EKeys::Gamepad_DPad_Down, 8.3);
        else if (Cross(8.3)) Grip->Vote(false);
    }
    if (Time > 9 && Time < 11)
        bVeto |= bSawVote && !Grip->Voting() && Grip->Generation() == 1;
    if (Time > 8.8 && Time < 12.4)
    {
        Self.RequestGait(EHorseGait::Trot);
        Self.AddMovementInput((FVector(700, -800, 0) - Self.GetActorLocation()).GetSafeNormal2D());
        if (Cross(10))
            Self.Jump();
        if (Cross(10.4))
            Self.StopJumping();
    }
    if (Gamepad)
        Tap(EKeys::Gamepad_RightShoulder, 12.6);
    else if (Cross(12.6))
        Body->RequestFlop();
    if (Gamepad)
        Modified(EKeys::Gamepad_DPad_Up, Lane == 0 ? 13.3 : 14.7);
    else if ((Cross(13.3) && Lane == 0) || (Lane != 0 && Cross(14.7)))
        Grip->Vote(true);
    if (Gamepad && FParse::Param(FCommandLine::Get(), TEXT("PaddockViews")))
        Tap(EKeys::Gamepad_LeftThumbstick, 16.5);
    if (Time > 15.5 && Grip->Generation() == 2 && !Grip->Held() && !Body->IsDown() && !Grip->Voting())
    {
        if (!bUpright)
            ReturnAt = Self.GetActorLocation();
        bUpright = true;
        Self.RequestGait(EHorseGait::Canter);
        Self.AddMovementInput(FVector(1, -.14 * Lane, 0).GetSafeNormal());
        bRecovered |= FVector::Dist2D(ReturnAt, Self.GetActorLocation()) > 230;
    }
    if (FApp::CanEverRender() && FParse::Param(FCommandLine::Get(), TEXT("PaddockViews")) &&
        (Cross(1.4) || Cross(2.4) || Cross(11.7) || Cross(17.8)))
        FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() /
            TEXT("ValidationCaptures/Local") / FString::Printf(TEXT("Paddock-%d.png"), int32(Time))), true, true);
    Previous = Time;
    if (Time > 23)
    {
        bDone = true;
        const FString Result = FString::Printf(TEXT("lane=%d grip=%d drop=%d launch=%d veto=%d reset=%d recovered=%d"),
            Lane, bGrip, bDropped, bLaunched, bVeto, bUpright, bRecovered);
        if (!bVeto || !bRecovered || (Lane < 2 && !bDropped) || (Lane == 3 && !bLaunched) ||
            (CheckRumble && Lane == 2 && !bKickPulse))
            Fail(Result);
        else
            Pass(Result);
    }
}
