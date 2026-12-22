#include "Features/RideFilm/RideFilm.h"
#include "Features/RideNaqeeb/RideNaqeeb.h"
#if __has_include("Features/MeadowLife/MeadowLife.h")
#include "Features/MeadowLife/MeadowLife.h"
#define RIDEFILM_CREATURES 1
#endif
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "InputKeyEventArgs.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Pasture.h"
#include "UnrealClient.h"

namespace RideFilm
{
namespace
{
constexpr float Warmup = 1.5f; // standing unrecorded, so the view and the last scene settle

float Hold(float T, float From, float To) { return FMath::SmoothStep(From, To, T); }
} // namespace

TArray<FScene> Scenes()
{
    const FKey W = EKeys::W, Fast = EKeys::LeftShift, Slow = EKeys::LeftControl, Hop = EKeys::SpaceBar;
    const auto Ahead = [](float) { return 0.f; };
    TArray<FScene> All;
    // Gallop flat out, then let go of everything.
    const TArray<FCue> Stop = {{.4f, Fast, true}, {.4f, W, true}, {3.4f, W, false}, {3.4f, Fast, false}};
    All.Add({TEXT("stop"), {-5800, 0}, 0, 7.5f, EView::Side, Stop, Ahead});
    All.Add({TEXT("hooves"), {-5800, 0}, 0, 5.5f, EView::Hooves, Stop, Ahead});
    // Weave at a canter.
    All.Add({TEXT("weave"), {-5700, 0}, 0, 7, EView::Front,
             {{.1f, EKeys::Three, true}, {.2f, EKeys::Three, false}, {.4f, W, true}, {6, W, false}},
             [](float T) { return T < 1.2f ? 0.f : 42 * FMath::Sin((FMath::Min(T, 5.7f) - 1.2f) * 2 * UE_PI / 2.25f); }});
    // Turn on the spot, both ways, then walk off.
    All.Add({TEXT("pivot"), {-4600, 0}, 0, 8.5f, EView::Side,
             {{.1f, EKeys::One, true}, {.2f, EKeys::One, false}, {.3f, W, true}, {.9f, W, false}, {7, W, true}},
             [](float T) { return 110 * Hold(T, 2, 2.6f) - 150 * Hold(T, 4.4f, 5.1f); }});
    // Canter over the rolling meadow, stop in the long grass and stand there.
    All.Add({TEXT("meadow"), {-5950, 620}, 0, 7, EView::Meadow,
             {{.1f, EKeys::Three, true}, {.2f, EKeys::Three, false}, {.3f, W, true}, {3.6f, W, false}}, Ahead});
    // Trot through the ford.
    All.Add({TEXT("ford"), {-1050, 1200}, 0, 6.5f, EView::Side,
             {{.1f, EKeys::Two, true}, {.2f, EKeys::Two, false}, {.3f, W, true}, {4.6f, W, false}}, Ahead});
    // Gallop through it.
    All.Add({TEXT("charge"), {-1500, 1200}, 0, 4, EView::Side,
             {{.1f, Fast, true}, {.1f, W, true}, {3.2f, W, false}, {3.2f, Fast, false}}, Ahead});
    // Walk in, stop where it is deepest and let the current run past.
    All.Add({TEXT("wade"), {-880, 1200}, 0, 8, EView::Side, {{.3f, W, true}, {2.6f, W, false}}, Ahead});
    // Nothing but the weather.
    All.Add({TEXT("breeze"), {4300, 800}, 0, 9, EView::Wide, {}, Ahead});
    // Gallop, jump, land, keep going, stop.
    All.Add({TEXT("jump"), {-5800, 0}, 0, 5.5f, EView::Side,
             {{.3f, Fast, true}, {.3f, W, true}, {2, Hop, true}, {2.35f, Hop, false}, {3.5f, W, false}, {3.5f, Fast, false}}, Ahead});
    All.Add({TEXT("idle"), {-4600, 0}, 0, 9, EView::Side, {}, Ahead});
    // The rider's own camera: off the trail, through the grass, a hard turn and a stop.
    All.Add({TEXT("ride"), {-5700, 0}, 0, 13, EView::Game,
             {{.4f, W, true}, {1, Fast, true}, {7, Fast, false}, {7, Slow, true}, {9, Slow, false}, {9, Fast, true},
              {10.6f, Fast, false}, {10.6f, W, false}},
             [](float T) { return 40 * Hold(T, 1.6f, 2.4f) - 75 * Hold(T, 3.4f, 4.4f) + 100 * Hold(T, 5.4f, 6.6f); }});
    // Watch a creature go about its business, then canter straight at it.
    const TArray<FCue> Charge = {{.1f, EKeys::Three, true}, {.2f, EKeys::Three, false}, {6, W, true}, {9.5f, W, false}};
    int32 Kind = 0;
    for (const TCHAR* Name : {TEXT("birds"), TEXT("hare"), TEXT("butterflies"), TEXT("perch")})
        All.Add({Name, {-4600, 0}, 0, 11, EView::Creature, Charge, Ahead, Kind++});
    return All;
}
} // namespace RideFilm

void URideFilmFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_DedicatedServer || UWorld::RemovePIEPrefix(World.GetMapName()) != TEXT("PineTrail"))
        return;
    auto* Film = NewObject<URideFilm>(World.GetWorldSettings(), TEXT("RideFilm"));
    Film->RegisterComponent();
}

URideFilm::URideFilm()
{
    PrimaryComponentTick.bCanEverTick = true;
    // Keys pressed here reach the next frame's input. Poses measured here are the ones it draws.
    PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

// Finds a creature with a clear run up to it.
bool URideFilm::FindQuarry(const FVector& From, int32 Kind)
{
#ifdef RIDEFILM_CREATURES
    const auto* Life = GetWorld()->GetWorldSettings()->FindComponentByClass<UMeadowLife>();
    if (Kind < 0 || !Life || !Life->Nearest(Kind, From, Stage))
        return false;
    for (Yaw = 0; Yaw < 360; Yaw += 15)
    {
        const FVector Back = Yaw == 0 ? FVector(-1, 0, 0) : -FRotator(0, Yaw, 0).Vector();
        FHitResult Hit;
        const FVector Lift(0, 0, 110);
        if (!GetWorld()->SweepSingleByChannel(Hit, Stage + Back * 1700 + Lift, Stage - Back * 700 + Lift, FQuat::Identity, ECC_Pawn,
                                              FCollisionShape::MakeSphere(70)))
            break;
    }
    return true;
#else
    return false;
#endif
}

void URideFilm::Begin(AHorseRunner& Horse, APlayerController& Controller)
{
    const auto& Scene = Scenes[Index];
    Clock = -RideFilm::Warmup;
    Horse.GetCharacterMovement()->StopMovementImmediately();
    FVector2D Start = Scene.Start;
    Yaw = Scene.Yaw;
    if (FindQuarry(Horse.GetActorLocation(), Scene.Quarry))
        Start = FVector2D(Stage - FRotator(0, Yaw, 0).Vector() * 1700);
    FHitResult Floor;
    const FVector Above(Start, 600);
    FCollisionQueryParams Query(SCENE_QUERY_STAT(RideFilm), false, &Horse);
    GetWorld()->LineTraceSingleByChannel(Floor, Above, Above - FVector(0, 0, 1200), ECC_Pawn, Query);
    const double Z = (Floor.bBlockingHit ? Floor.ImpactPoint.Z : 0) + Horse.GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 3;
    Horse.SetActorLocationAndRotation(FVector(Start, Z), FRotator(0, Yaw, 0), false, nullptr, ETeleportType::TeleportPhysics);
    Controller.SetControlRotation(FRotator(0, Yaw, 0));
    Horse.RequestGait(EHorseGait::Walk);
    Asked = 0;
    Focus = Horse.GetActorLocation();
    FocusVelocity = FVector::ZeroVector;
    FloorZ = Focus.Z;
    if (Scene.View == RideFilm::EView::Game)
        Controller.SetViewTarget(&Horse);
    else
    {
        if (!Camera)
        {
            Camera = GetWorld()->SpawnActor<ACameraActor>();
            Camera->GetCameraComponent()->bConstrainAspectRatio = false;
        }
        Controller.SetViewTarget(Camera);
    }
    UE_LOG(LogTemp, Display, TEXT("RideFilm scene %s at %s facing %.0f"), Scene.Name, *Horse.GetActorLocation().ToCompactString(), Yaw);
}

void URideFilm::Aim(AHorseRunner& Horse, APlayerController& Controller, float DeltaTime)
{
    const auto& Scene = Scenes[Index];
    if (Scene.View == RideFilm::EView::Game || !Camera)
        return;
    // A critically damped camera operator who matches the horse's speed.
    const FVector Velocity = Horse.GetVelocity();
    constexpr double Stiff = 5;
    FocusVelocity += ((Horse.GetActorLocation() - Focus) * (Stiff * Stiff) + (Velocity - FocusVelocity) * (2 * Stiff)) * DeltaTime;
    Focus += FocusVelocity * DeltaTime;
    const FRotator Heading(0, Yaw, 0);
    FVector Eye, Look;
    float Fov = 48;
    // Follow slopes slowly and jumps hardly at all, so height reads against the ground.
    FloorZ = FMath::Lerp(FloorZ, float(Focus.Z), 1 - FMath::Exp(-1.2f * DeltaTime));
    const FVector At(Focus.X, Focus.Y, FloorZ);
    switch (Scene.View)
    {
    case RideFilm::EView::Hooves:
        Eye = At + Heading.RotateVector(FVector(20, 400, -22));
        Look = At + Heading.RotateVector(FVector(0, 0, -45));
        Fov = 42;
        break;
    case RideFilm::EView::Front:
        Eye = At + Heading.RotateVector(FVector(640, 150, 40));
        Look = At + FVector(0, 0, 0);
        break;
    case RideFilm::EView::Meadow:
        // High enough to see over the grass, and far enough back to see it recover.
        Eye = At + Heading.RotateVector(FVector(-60, -540, 170));
        Look = At + Heading.RotateVector(FVector(-90, 0, -20));
        Fov = 55;
        break;
    case RideFilm::EView::Wide:
        Eye = At + Heading.RotateVector(FVector(-620, 330, 130));
        Look = At + Heading.RotateVector(FVector(400, 60, 130));
        Fov = 65;
        break;
    case RideFilm::EView::Creature:
        // Lies in the grass beside it, and stays there as the horse goes by.
        Eye = Stage + Heading.RotateVector(FVector(60, 260, 120));
        Look = Stage + Heading.RotateVector(FVector(-20, 0, 12 + 60 * FMath::SmoothStep(6.f, 8.f, Clock)));
        Fov = FMath::Lerp(34.f, 75.f, FMath::SmoothStep(6.f, 7.5f, Clock));
        break;
    default:
        Eye = At + Heading.RotateVector(FVector(0, 620, 60));
        Look = At + FVector(0, 0, 10);
    }
    Camera->SetActorLocationAndRotation(Eye, (Look - Eye).Rotation());
    Camera->GetCameraComponent()->SetFieldOfView(Fov);
}

void URideFilm::Measure(AHorseRunner& Horse)
{
    auto* Mesh = Horse.FindComponentByClass<UNaqeebMesh>();
    if (!Table || !Mesh)
        return;
    const FVector At = Horse.GetActorLocation(), V = Horse.GetVelocity();
    fprintf(Table, "%d,%s,%.4f,%.2f,%.2f,%.2f,%.2f,%.1f,%.1f,%.1f,%d", Written, TCHAR_TO_ANSI(Scenes[Index].Name), Clock,
            At.X, At.Y, At.Z, Horse.GetActorRotation().Yaw, V.X, V.Y, V.Z, Horse.GetCharacterMovement()->IsFalling());
    for (const TCHAR* Bone : {TEXT("Hoof_F_L"), TEXT("Hoof_F_R"), TEXT("Hoof_H_L"), TEXT("Hoof_H_R"), TEXT("Pelvis"), TEXT("Chest"), TEXT("Head"), TEXT("Tail5")})
    {
        const FVector Place = Mesh->GetSocketLocation(Bone);
        fprintf(Table, ",%.2f,%.2f,%.2f", Place.X, Place.Y, Place.Z);
    }
    const FRotator Chest = (Mesh->GetSocketQuaternion(TEXT("Head")) * Mesh->GetSocketQuaternion(TEXT("Chest")).Inverse()).Rotator();
    fprintf(Table, ",%.2f,%.2f,%.2f\n", Chest.Yaw, Chest.Pitch, Chest.Roll);
}

void URideFilm::Finish()
{
    if (Frames)
        fclose(Frames);
    if (Table)
        fclose(Table);
    Frames = Table = nullptr;
}

void URideFilm::EndPlay(const EEndPlayReason::Type Reason)
{
    UGameViewportClient::OnScreenshotCaptured().RemoveAll(this);
    Finish();
    Super::EndPlay(Reason);
}

void URideFilm::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(DeltaTime, TickType, Tick);
    auto* PC = GetWorld()->GetFirstPlayerController();
    auto* Horse = PC ? Cast<AHorseRunner>(PC->GetPawn()) : nullptr;
    if (!Horse || Index == INT32_MAX)
        return;
    if (Index < 0)
    {
        // Let the world finish loading and compiling shaders at an ordinary pace first.
        if ((Clock += DeltaTime) < 8)
            return;
        const TCHAR* Line = FCommandLine::Get();
        FString Base, Only;
        FParse::Value(Line, TEXT("RideFilm="), Base);
        FParse::Value(Line, TEXT("RideFilmScenes="), Only, false);
        Scenes = RideFilm::Scenes();
        if (!Only.IsEmpty())
        {
            TArray<FString> Names;
            Only.ParseIntoArray(Names, TEXT(","));
            Scenes.RemoveAll([&](const RideFilm::FScene& Scene) { return !Names.Contains(Scene.Name); });
        }
        if (!Base.IsEmpty())
        {
            Table = fopen(TCHAR_TO_UTF8(*(Base + TEXT(".csv"))), "w");
            if (FApp::CanEverRender())
                Frames = fopen(TCHAR_TO_UTF8(*(Base + TEXT(".bgra"))), "wb");
        }
        if (Table)
            fprintf(Table, "frame,scene,t,x,y,z,yaw,vx,vy,vz,falling,fl_x,fl_y,fl_z,fr_x,fr_y,fr_z,hl_x,hl_y,hl_z,hr_x,hr_y,hr_z,"
                           "pelvis_x,pelvis_y,pelvis_z,chest_x,chest_y,chest_z,head_x,head_y,head_z,tail_x,tail_y,tail_z,head_yaw,head_pitch,head_roll\n");
        if (Frames)
            UGameViewportClient::OnScreenshotCaptured().AddWeakLambda(this, [this](int32 Width, int32 Height, const TArray<FColor>& Pixels) {
                if (Frames)
                    fwrite(Pixels.GetData(), sizeof(FColor), Pixels.Num(), Frames);
            });
        Index = 0;
        if (Scenes.Num())
            Begin(*Horse, *PC);
    }
    if (!Scenes.IsValidIndex(Index))
    {
        Index = INT32_MAX;
        UE_LOG(LogTemp, Display, TEXT("RideFilm done: %d frames"), Written);
        // The last requested frame is read back after this tick, so close on the way out.
        FPlatformMisc::RequestExit(false, TEXT("RideFilm"));
        return;
    }
    const auto& Scene = Scenes[Index];
    Aim(*Horse, *PC, DeltaTime);
    if (Clock >= 0)
    {
        Measure(*Horse);
        if (Frames)
            FScreenshotRequest::RequestScreenshot(TEXT("RideFilm"), false, false);
        ++Written;
    }
    const float Next = Clock + DeltaTime;
    for (const auto& Cue : Scene.Cues)
        if (Cue.At > Clock && Cue.At <= Next)
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(Cue.Key, Cue.bDown ? IE_Pressed : IE_Released, Cue.bDown ? 1 : 0));
    const float Want = Scene.Look(FMath::Max(0.f, Next));
    PC->SetControlRotation(FRotator(0, PC->GetControlRotation().Yaw + Want - Asked, 0));
    Asked = Want;
    Clock = Next;
    if (Clock < Scene.Seconds)
        return;
    for (const FKey& Key : {EKeys::W, EKeys::LeftShift, EKeys::LeftControl, EKeys::SpaceBar})
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Released, 0));
    if (Scenes.IsValidIndex(++Index))
        Begin(*Horse, *PC);
}
