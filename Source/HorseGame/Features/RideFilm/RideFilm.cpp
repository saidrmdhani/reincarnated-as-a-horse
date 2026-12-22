#include "Features/RideFilm/RideFilm.h"
#include "Features/PineValley/ValleyMotion.h"
#include "Features/RideNaqeeb/RideNaqeeb.h"
#if __has_include("Features/MeadowLife/MeadowLife.h")
#include "Features/MeadowLife/MeadowLife.h"
#define RIDEFILM_CREATURES 1
#endif
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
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
constexpr float Glance = 2;    // seconds spent looking for a creature in one place
constexpr int32 Haunts = 24;   // places to look before giving up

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
    int32 Kind = 0;
    for (const TCHAR* Name : {TEXT("birds"), TEXT("hare"), TEXT("butterflies"), TEXT("perch")})
    {
        const TArray<FCue> Charge = {{.1f, EKeys::Three, true}, {.2f, EKeys::Three, false}, {6, W, true}, {Kind == 3 ? 8.2f : 9.5f, W, false}};
        All.Add({Name, {-4600, 0}, 0, 11, EView::Creature, Charge, Ahead, Kind++});
    }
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

#ifdef RIDEFILM_CREATURES
static const UMeadowLife* Creatures(const UWorld& World)
{
    return World.GetWorldSettings()->FindComponentByClass<UMeadowLife>();
}
#endif

// Finds the creature with the clearest view of it, and a clear run up to it.
bool URideFilm::FindQuarry(int32 Kind)
{
#ifdef RIDEFILM_CREATURES
    const UWorld& World = *GetWorld();
    // How close the camera lies, and how high: songbird, hare, butterfly, perched songbird.
    constexpr double Off[] = {190, 270, 120, 190}, Up[] = {45, 60, 32, 25};
    // How much of a run up the horse takes. A straight stretch of rail is short.
    const double Run = Kind == 3 ? 1200 : 1700, Past = Kind == 3 ? 400 : 700;
    TArray<UInstancedStaticMeshComponent*> Plants;
    for (TActorIterator<AActor> It(&World); It; ++It)
        It->ForEachComponent<UHierarchicalInstancedStaticMeshComponent>(false, [&](auto* Found) {
            if (Found->GetStaticMesh())
                Plants.Add(Found);
        });
    const auto Clear = [&](const FVector& From, const FVector& To) {
        const FCollisionQueryParams Params(SCENE_QUERY_STAT(RideFilmView), true);
        return !World.LineTraceTestByChannel(From, To, ECC_Camera, Params) && !World.LineTraceTestByChannel(From, To, ECC_Visibility, Params);
    };
    int32 Least = MAX_int32;
    for (const auto& Seen : Creatures(World)->Seen(Kind))
        for (int32 Turn = 0; Turn < 144; ++Turn)
        {
            const FRotator Heading(0, Turn / 2 * 5, 0);
            const double Side = Turn % 2 ? 1 : -1;
            const FVector Close = Seen.At + Heading.RotateVector(FVector(40, Side * Off[Kind], Up[Kind]));
            const FVector Back = Kind == 2 ? Close + Close - Seen.At :
                                           Close + Heading.RotateVector(Kind == 3 ? FVector(150, Side * 110, 35) : FVector(420, Side * 330, 90));
            const FVector Lift(0, 0, 110), Middle = Seen.At + FVector(0, 0, 8);
            // Behind the rail a bird sits on, just past a butterfly and straight at anything else.
            const FVector Along = Heading.Vector(), Path = Seen.At + Heading.RotateVector(FVector(0, -Side * (Kind == 3 ? 230 : Kind == 2 ? 110 : 0), 0));
            FHitResult Hit, Ground[3];
            bool bLevel = true;
            for (int32 I = 0; I < 3; ++I)
            {
                const FVector Under = Path - Along * (Run * (1 - .5 * I));
                bLevel &= World.LineTraceSingleByChannel(Ground[I], Under + FVector(0, 0, 300), Under - FVector(0, 0, 500), ECC_Pawn) &&
                          FMath::Abs(Ground[I].ImpactPoint.Z - Ground[0].ImpactPoint.Z) < 45 && !PineValley::InStream(Ground[I].ImpactPoint);
            }
            if (!bLevel || !Clear(Close, Middle) || !Clear(Back, Close) || !Clear(Back, Seen.At + Lift) || !Clear(Back, Path - Along * (Run * .4) + Lift))
                continue;
            const FVector Floor(0, 0, Ground[2].ImpactPoint.Z - Path.Z);
            if (World.SweepSingleByChannel(Hit, Path - Along * Run + Floor + Lift, Path + Along * Past + Floor + Lift, FQuat::Identity,
                                           ECC_Pawn, FCollisionShape::MakeSphere(70)))
                continue;
            // Grass and ferns answer no traces.
            int32 Cover = 0;
            for (const auto* Plant : Plants)
                for (const double Part : {.25, .5, .8})
                    Cover += Plant->GetInstancesOverlappingSphere(FMath::Lerp(Middle, Close, Part), 6).Num();
            if (Cover < Least)
                Least = Cover, Prey = Seen.Slot, Stage = Path - Along * Run, Perch = Gaze = Seen.At, Yaw = Heading.Yaw, Eyes[0] = Close, Eyes[1] = Back, Swing = Close - Seen.At;
        }
    return Least < MAX_int32;
#else
    return false;
#endif
}

void URideFilm::Begin(AHorseRunner& Horse, APlayerController& Controller)
{
    const auto& Scene = Scenes[Index];
    Clock = -RideFilm::Warmup;
    bSeeking = false;
    Horse.GetCharacterMovement()->StopMovementImmediately();
    FVector2D Start = Scene.Start;
    Yaw = Scene.Yaw;
#ifdef RIDEFILM_CREATURES
    if (Scene.Quarry >= 0 && Creatures(*GetWorld()) && Sought < RideFilm::Haunts)
    {
        if (FindQuarry(Scene.Quarry))
            Start = FVector2D(Stage);
        else
        {
            // Nothing to film here. Look somewhere else along the valley.
            Start = {-5600. + 1600 * (Sought % 8), 1900. * (Sought / 8 - 1)};
            bSeeking = true;
            Clock = -RideFilm::Glance;
            ++Sought;
        }
    }
#endif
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
    if (Scene.View == RideFilm::EView::Game || bSeeking)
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
    {
        // Lies in the grass watching it, then draws back to take in the horse and what the creature makes of it.
        const float Wide = FMath::SmoothStep(5.f, 6.5f, Clock);
#ifdef RIDEFILM_CREATURES
        if (const auto* Life = Creatures(*GetWorld()))
            Gaze = FMath::Lerp(Gaze, Life->Where(Scene.Quarry % 3, Prey), 1 - FMath::Exp(-7 * DeltaTime));
#endif
        if (Scene.Quarry == 2)
        {
            // Too small for that. The camera goes along with it, and round whatever comes between them.
            const FCollisionQueryParams Params(SCENE_QUERY_STAT(RideFilmFollow), true);
            FVector Off = Eyes[1] - Eyes[0];
            for (int32 Turn = 0; Turn < 24; ++Turn)
            {
                const FVector Try = Off.RotateAngleAxis((Turn % 2 ? -7.5 : 7.5) * (Turn + 1) / 2, FVector::UpVector);
                if (GetWorld()->LineTraceTestByChannel(Gaze, Gaze + Try * 1.3, ECC_Camera, Params))
                    continue;
                Off = Turn ? Try : Off;
                break;
            }
            Eyes[1] = Eyes[0] + Off;
            Swing = FMath::Lerp(Swing, Off, 1 - FMath::Exp(-3 * DeltaTime));
            Eye = Gaze + Swing;
            Look = Gaze + FVector(0, 0, 6);
            Fov = 36;
            break;
        }
        Eye = FMath::Lerp(Eyes[0], Eyes[1], Wide);
        // Once it has gone, or the horse has arrived, the horse is what there is to see.
        Look = Perch + (Gaze - Perch).GetClampedToMaxSize(FMath::Lerp(2000., Scene.Quarry == 3 ? 45. : 160., Wide)) +
               FVector(0, 0, FMath::Lerp(Scene.Quarry == 1 ? 20.f : 8.f, Scene.Quarry == 3 ? 30.f : 45.f, Wide));
        Look = FMath::Lerp(Look, At + FVector(0, 0, 20), .8 * FMath::SmoothStep(8.6f, 10.f, Clock));
        Fov = FMath::Lerp(Scene.Quarry == 1 ? 32.f : 26.f, Scene.Quarry == 3 ? 52.f : 58.f, Wide);
        break;
    }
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
    if (bSeeking)
    {
        if ((Clock += DeltaTime) >= 0)
            Begin(*Horse, *PC);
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
    Sought = 0;
    if (Scenes.IsValidIndex(++Index))
        Begin(*Horse, *PC);
}
