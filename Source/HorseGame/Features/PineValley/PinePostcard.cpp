#include "Features/PineValley/PinePostcard.h"
#include "Features/PineValley/ValleyMotion.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Pasture.h"
#include "TimerManager.h"
#include "UnrealClient.h"

void UPinePostcardFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() != NM_Client || World.GetMapName() != TEXT("PineTrail"))
        return;

    const TCHAR* Line = FCommandLine::Get();
    const bool bTour = FParse::Param(Line, TEXT("PineTour")), bStream = FParse::Param(Line, TEXT("PineStream"));
    const bool bRide = FParse::Param(Line, TEXT("PineRide")), bShots = FParse::Param(Line, TEXT("PineShots"));
    if (bTour || bStream || bRide || bShots)
    {
        auto* Guide = NewObject<UPineGuide>(World.GetWorldSettings());
        Guide->bStream = bStream;
        Guide->bShots = bShots;
        Guide->bCapture = FApp::CanEverRender() && !bRide;
        Guide->bRepeat = bRide;
        Guide->RegisterComponent();
        return;
    }
    if (!FApp::CanEverRender())
        return;

    FTimerHandle Timer;
    if (FParse::Param(Line, TEXT("PineTimelapse")))
    {
        // One frame a second for 80 seconds from the riding camera, for a weather turn on video.
        auto* Guide = NewObject<UPineGuide>(World.GetWorldSettings());
        Guide->bCapture = false;
        Guide->bRepeat = true;
        Guide->RegisterComponent();
        World.GetTimerManager().SetTimer(Timer, [this, Frame = 0]() mutable {
            FScreenshotRequest::RequestScreenshot(FString::Printf(TEXT("PineLapse_%03d"), Frame), false, false);
            if (++Frame == 80)
                GetWorld()->GetTimerManager().ClearTimer(FilmTimer);
        }, 1.f, true, 4.f);
        FilmTimer = Timer;
        return;
    }
    if (FParse::Param(Line, TEXT("PineFilm")))
    {
        // Capture only on explicit request. Keep disk writes out of performance runs.
        World.GetTimerManager().SetTimer(Timer, [this, Frame = 0]() mutable {
            FScreenshotRequest::RequestScreenshot(TEXT("PineFilm"), false, true);
            if (++Frame == 180)
                GetWorld()->GetTimerManager().ClearTimer(FilmTimer);
        }, 1.f / 30.f, true, 3.f);
        FilmTimer = Timer;
        return;
    }
    World.GetTimerManager().SetTimer(Timer, [] {
        FScreenshotRequest::RequestScreenshot(TEXT("PineTrail"), false, true);
    }, 5.f, false);
}

UPineGuide::UPineGuide()
{
    PrimaryComponentTick.bCanEverTick = true;
}

void UPineGuide::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(DeltaTime, TickType, Tick);
    const auto* PC = GetWorld()->GetFirstPlayerController();
    auto* Horse = PC ? Cast<AHorseRunner>(PC->GetPawn()) : nullptr;
    if (!Horse)
        return;
    // Let shaders and the meadow settle before moving.
    Elapsed += DeltaTime;
    const float T = Elapsed - 3;
    if (T < 0)
        return;

    if (bShots)
    {
        Shoot(*Horse, T);
        return;
    }
    const FVector At = Horse->GetActorLocation();
    FVector Target;
    int32 Gait = 3;
    if (bStream)
    {
        // Leave the fenced approach before the bridge, walk along the bank to a lane between the
        // boulders, step down into the channel and wade upstream. A blocked lane tries the next.
        const bool bIn = PineValley::InStream(At) && At.Z < 60;
        if (FVector::Dist2D(At, LastAt) > 20)
            LastAt = At, Stuck = 0;
        else if ((Stuck += DeltaTime) > 1.5f && !bIn && At.X > -1100)
            Lane += 1, Stuck = 0;
        const float LaneY = 500 + 260 * Lane;
        if (bIn)
            Target = FVector(-420, At.Y + 900, 0);
        else if (At.X < -1100)
            Target = FVector(-950, 0, 0); // out of the fenced approach first
        else
            Target = FMath::Abs(At.Y - LaneY) > 80 ? FVector(-950, LaneY, 0) : FVector(-420, LaneY, 0);
        Gait = 1;
        if (FMath::Fmod(T, 2.f) < DeltaTime)
            UE_LOG(LogTemp, Display, TEXT("PineStream at %s in=%d lane=%d"), *At.ToCompactString(), bIn, Lane);
        if (bCapture && bIn && T >= NextShot && Shots < 5)
        {
            FScreenshotRequest::RequestScreenshot(TEXT("PineStream"), false, true);
            NextShot = T + 0.7f;
            ++Shots;
        }
    }
    else
    {
        // Gallop up the trail, then canter back toward the start.
        const float Cycle = bRepeat ? FMath::Fmod(T, 26.f) : T;
        const bool bBack = Cycle > 11;
        const float Ahead = At.X + (bBack ? -900 : 900);
        Target = FVector(Ahead, PineValley::TrailY(Ahead), 0);
        Gait = Cycle < 1.5f ? 1 : bBack ? 2 : 3;
        if (bCapture && T >= NextShot && Shots < 8)
        {
            FScreenshotRequest::RequestScreenshot(TEXT("PineTour"), false, true);
            NextShot = T + 2;
            ++Shots;
        }
    }
    if (Requested != Gait)
    {
        Horse->RequestGait(static_cast<EHorseGait>(Gait));
        Requested = Gait;
    }
    Horse->AddMovementInput((Target - At).GetSafeNormal2D());
}

namespace
{
struct FView
{
    const TCHAR* Name;
    FVector Eye, Look;
};
// Fixed review cameras around the bridge (the horse stands mid-deck at about -400, 0).
const FView Views[] = {
    {TEXT("BridgeBank"), {-950, -1100, 150}, {-400, 0, 90}},
    {TEXT("StreamLevel"), {-420, 1250, 5}, {-400, 0, 70}},
    {TEXT("Meadow"), {600, 1500, 160}, {-200, 300, 120}},
    {TEXT("DarkPines"), {900, -2300, 150}, {500, 0, 80}},
    {TEXT("ValleyHigh"), {-2600, 1800, 1500}, {400, -300, 0}},
    {TEXT("CabinBend"), {2600, -900, 210}, {-400, 0, 120}},
    {TEXT("TowardSun"), {-1500, 120, 180}, {2000, -200, 500}},
};
} // namespace

void UPineGuide::Shoot(AHorseRunner& Horse, float T)
{
    // Walk onto the middle of the bridge and stand there.
    const FVector At = Horse.GetActorLocation();
    const FVector Stand(-400, 0, At.Z);
    if (Requested != 0)
    {
        Horse.RequestGait(EHorseGait::Walk);
        Requested = 0;
    }
    if (FVector::Dist2D(At, Stand) > 60 && T < 14)
    {
        Horse.AddMovementInput((Stand - At).GetSafeNormal2D());
        return;
    }
    if (NextShot == 0)
        NextShot = T + 2;
    if (T < NextShot || Shots > int32(UE_ARRAY_COUNT(Views)))
        return;
    auto* PC = GetWorld()->GetFirstPlayerController();
    if (Shots == 0)
        FScreenshotRequest::RequestScreenshot(TEXT("PineShot_Riding"), false, false);
    else
    {
        const FView& View = Views[Shots - 1];
        if (!Camera.IsValid())
        {
            Camera = GetWorld()->SpawnActor<ACameraActor>();
            Camera->GetCameraComponent()->SetFieldOfView(70);
            Camera->GetCameraComponent()->bConstrainAspectRatio = false;
        }
        Camera->SetActorLocationAndRotation(View.Eye, (View.Look - View.Eye).Rotation());
        PC->SetViewTarget(Camera.Get());
        // Capture next frame once the view has settled.
        GetWorld()->GetTimerManager().SetTimerForNextTick([Name = FString(View.Name)] {
            FScreenshotRequest::RequestScreenshot(TEXT("PineShot_") + Name, false, false);
        });
    }
    ++Shots;
    NextShot = T + 1.5f;
}
