#include "Features/Falaj/FalajProbe.h"

#include "EngineUtils.h"
#include "Features/DateGrove/DateGrove.h"
#include "Features/DateGrove/GroveRoute.h"
#include "Features/Falaj/Falaj.h"
#include "GameFramework/PlayerState.h"
#include "Misc/Paths.h"
#include "Pasture.h"
#include "UnrealClient.h"

namespace
{
bool FalajRideTo(AHorseRunner& Horse, const FVector& Goal, double Reach)
{
    const FVector Way = Goal - Horse.GetActorLocation();
    if (Way.SizeSquared2D() <= FMath::Square(Reach))
        return true;
    Horse.AddMovementInput(Way.GetSafeNormal2D());
    return false;
}

void FalajCapture(const TCHAR* Name)
{
    FString Folder;
    if (FParse::Value(FCommandLine::Get(), TEXT("FalajCapture="), Folder) && GIsClient)
        FScreenshotRequest::RequestScreenshot(FPaths::Combine(Folder, Name), false, false);
}

bool FalajPeerAtWheel(AHorseRunner& Self, const FVector& Target)
{
    for (TActorIterator<AHorseRunner> It(Self.GetWorld()); It; ++It)
        if (*It != &Self && FVector::DistSquared2D(It->GetActorLocation(), Target) < FMath::Square(65.))
            return true;
    return false;
}
}

void UFalajProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    auto* Works = AFalaj::Find(*GetWorld());
    const auto* Grove = ADateGrove::Find(GetWorld());
    auto* Rider = Self.FindComponentByClass<UFalajRider>();
    if (!Works || !Grove || !Rider)
    {
        if (Elapsed > 5)
            Fail(TEXT("PineTrail did not spawn the grove, falaj or rider component"));
        return;
    }
    if (Step < 8 && Elapsed > 75)
    {
        Fail(FString::Printf(TEXT("step %d timed out at %s"), Step, *Self.GetActorLocation().ToString()));
        return;
    }
    const FVector Tray = Grove->GetActorLocation();
    const FVector At = Self.GetActorLocation();
    if (!FilmFolder.IsEmpty() && Step < 8 && Elapsed >= NextFrame && !FScreenshotRequest::IsScreenshotRequested())
    {
        const FString Frame = FString::Printf(TEXT("frame-%05d.png"), FilmFrame++);
        FScreenshotRequest::RequestScreenshot(FPaths::Combine(FilmFolder, Frame), false, false);
        NextFrame = (FilmFrame + 1) / 15.0;
    }
    if (Step == 0)
    {
        for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        {
            const auto* Peer = *It;
            if (Peer == &Self || !Peer->GetPlayerState() || !Self.GetPlayerState())
                continue;
            bOperator = Self.GetPlayerState()->GetPlayerId() < Peer->GetPlayerState()->GetPlayerId();
            FParse::Value(FCommandLine::Get(), TEXT("FalajFilm="), FilmFolder);
            if (bOperator)
                Rider->ServerOperate(); // rejected at the normal start
            Self.RequestGait(EHorseGait::Gallop);
            Step = 1;
            return;
        }
        return;
    }
    if (Step < 3 && Works->PowersWheel())
    {
        Fail(TEXT("the gate changed before a rider reached it"));
        Step = 8;
        return;
    }
    switch (Step)
    {
    case 1:
        if (const auto Aim = dategrove::valleyAim(At.X, Tray.X, !bOperator))
            FalajRideTo(Self, FVector(Aim->x, Aim->y, 0), 40);
        else
        {
            Self.RequestGait(EHorseGait::Trot);
            Step = 2;
        }
        break;
    case 2:
        if (FalajRideTo(Self, Tray + FVector(-400, bOperator ? 55 : 215, 0), 90))
        {
            Self.RequestGait(EHorseGait::Walk);
            if (bOperator)
                FalajCapture(TEXT("01-grove.png"));
            Step = 3;
        }
        break;
    case 3:
        if (!bOperator && !bLinedUp)
        {
            // Approach from the trail side so the rider can see the face of the wheel.
            bLinedUp = FalajRideTo(Self, Works->WheelApproach() - FVector(0, 300, 0), 55);
            return;
        }
        if (!FalajRideTo(Self, bOperator ? Works->GateApproach() : Works->WheelApproach(), 40))
            return;
        if (bOperator && !Works->CanOperate(Self))
            return;
        Step = 4;
        TurnedAt = Elapsed;
        break;
    case 4:
        if (bOperator && Elapsed - TurnedAt > 2.0 && FalajPeerAtWheel(Self, Works->WheelApproach()))
        {
            FalajCapture(TEXT("02-gate.png"));
            StartRotation = Works->WheelRotation();
            Rider->ServerOperate();
            Step = 5;
        }
        else if (!bOperator && Works->PowersWheel())
        {
            TurnedAt = Elapsed;
            StartRotation = Works->WheelRotation();
            Step = 5;
        }
        break;
    case 5:
        if (!Works->PowersWheel())
            return;
        if (bOperator)
            TurnedAt = Elapsed;
        Step = 6;
        break;
    case 6:
        if (!bOperator && Works->PowersWheel() && Elapsed - TurnedAt > 1.5 && Elapsed - TurnedAt - DeltaTime <= 1.5)
            FalajCapture(TEXT("03-wheel.png"));
        if (bOperator && Works->PowersWheel() && Elapsed - TurnedAt > 6)
        {
            Rider->ServerOperate();
            TurnedAt = Elapsed + 75;
        }
        if (!Works->PowersWheel())
        {
            StopRotation = Works->WheelRotation();
            TurnedAt = Elapsed;
            Step = 7;
        }
        break;
    case 7:
        if (Elapsed - TurnedAt > 1)
        {
            // NullRHI probes exercise the replicated state without rotating rendered meshes.
            if (FApp::CanEverRender() &&
                (StartRotation.AngularDistance(Works->WheelRotation()) < 0.1 ||
                 StopRotation.AngularDistance(Works->WheelRotation()) > 0.12))
                Fail(TEXT("the wheel did not turn and stop on the rendered client"));
            else
                Pass(bOperator ? TEXT("rode from the PineTrail start to the grove and switched both outlets") :
                                TEXT("rode from the PineTrail start to the wheel and saw it power up and stop"));
            Step = 8;
        }
        break;
    }
}
