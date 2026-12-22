#include "Features/George/GeorgeRideProbe.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "Features/George/George.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Pasture.h"
#include "UnrealClient.h"

namespace
{
const TCHAR* const GeorgeRideChores[] = {TEXT("Wake"),  TEXT("Feed"),  TEXT("Apples"), TEXT("Haul"),
                                         TEXT("Fence"), TEXT("Lunch"), TEXT("Tidy"),   TEXT("Sleep")};
const TCHAR* const GeorgeRideActs[] = {TEXT("Rest"), TEXT("Rise"),   TEXT("Look"), TEXT("Walk"),    TEXT("Take"), TEXT("Put"),
                                       TEXT("Pour"), TEXT("Hammer"), TEXT("Eat"),  TEXT("LieDown"), TEXT("Wait"), TEXT("GiveUp")};
static_assert(UE_ARRAY_COUNT(GeorgeRideChores) == george::kChores && UE_ARRAY_COUNT(GeorgeRideActs) == george::kActs);

constexpr double GeorgeRideAside = 170, GeorgeRideShort = 210; // the horse stands beside and short of what it frames
constexpr double GeorgeRideArm = 570;                          // the camera's distance behind the horse
constexpr double GeorgeRideSettle = 1.1;                       // seconds the camera needs after the horse is moved

double GeorgeRideCameraYaw(const AHorseRunner& Self)
{
    const auto* PC = Cast<APlayerController>(Self.GetController());
    return PC && PC->PlayerCameraManager ? PC->PlayerCameraManager->GetCameraRotation().Yaw : Self.GetActorRotation().Yaw;
}
} // namespace

void UGeorgeRideProbe::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    static const bool bShots = FParse::Param(FCommandLine::Get(), TEXT("GeorgeShots"));
    if (!bShots)
    {
        Super::TickComponent(Delta, Type, Tick);
        return;
    }
    // The photographer rides alone, so skip the two-player gate of UPastureProbe.
    UActorComponent::TickComponent(Delta, Type, Tick);
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    const AGeorge* George = AGeorge::Find(GetWorld());
    if (GetNetMode() == NM_Client && Horse && Horse->IsLocallyControlled() && George)
    {
        Shoot(*Horse, *George);
        Elapsed += Delta;
    }
}

void UGeorgeRideProbe::Drive(AHorseRunner& Self, float Delta)
{
    const AGeorge* George = AGeorge::Find(GetWorld());
    if (George)
    {
        Ride(Self, *George, Delta);
    }
    else if (Elapsed > 20)
    {
        Fail(TEXT("there is no George to ride round"));
    }
}

void UGeorgeRideProbe::Ride(AHorseRunner& Self, const AGeorge& George, float Delta)
{
    // Round the trough, past the crate and the hut, and back behind the stump.
    static const FVector2D Loop[] = {{1200, -800}, {1200, 80}, {1720, 20}, {1790, -300}, {2370, -330}, {2310, -830}, {1800, -850}};
    if (Leg == 0 && Ridden == 0)
    {
        Stand(Self, FVector(1200, -700, 0), 90);
    }
    const FVector At = Self.GetActorLocation();
    const FVector Goal(Loop[(Leg + 1) % UE_ARRAY_COUNT(Loop)], 0);
    if (FVector::Dist2D(At, Goal) < 160)
    {
        ++Leg;
    }
    Self.RequestGait(EHorseGait::Trot);
    Self.AddMovementInput((Goal - At).GetSafeNormal2D());
    Ridden += Self.GetVelocity().Size2D() * Delta;

    const auto* PC = Cast<APlayerController>(Self.GetController());
    if (PC && PC->PlayerCameraManager)
    {
        const george::Vec Spot = george::place(George.GetState(), AGeorge::ServerNow(*GetWorld()));
        const FVector Eye = PC->PlayerCameraManager->GetCameraLocation();
        const FVector To = FVector(Spot.x, Spot.y, Eye.Z) - Eye;
        const FVector Ahead = PC->PlayerCameraManager->GetCameraRotation().Vector().GetSafeNormal2D();
        OnScreen += To.Size() < 2500 && (To.GetSafeNormal2D() | Ahead) > .82 ? Delta : 0;
    }
    if (OnScreen > 5 && Ridden > 2500)
    {
        Pass(FString::Printf(TEXT("trotted %.0f m round the yard with George on screen for %.1f s"), Ridden / 100, OnScreen));
    }
    else if (Elapsed > 60)
    {
        Fail(FString::Printf(TEXT("only %.1f s with George on screen in %.0f m"), OnScreen, Ridden / 100));
    }
}

void UGeorgeRideProbe::Frame(AHorseRunner& Self, const george::Vec& Point, double Yaw)
{
    using namespace george;
    double Best = Yaw, Fewest = 1e9;
    double BestSide = 1;
    for (const double Turn : {0., 25., -25., 50., -50., 90., -90., 180.})
    {
        for (const double Side : {1., -1.})
        {
            const double R = FMath::DegreesToRadians(Yaw + Turn);
            const Vec Dir{FMath::Cos(R), FMath::Sin(R), 0}, Right{-Dir.y, Dir.x, 0};
            const Vec Horse = Point - Dir * GeorgeRideShort + Right * (Side * GeorgeRideAside);
            const Vec Eye = Horse - Dir * GeorgeRideArm;
            double Cost = FMath::Abs(Turn) / 100;
            for (const Block& B : blocks())
            {
                Cost += path::inside(B, 110, Horse) ? 10 : 0;
                Cost += path::crosses(B, 15, Eye, Point) ? 3 : 0;
            }
            if (Cost < Fewest)
            {
                Fewest = Cost, Best = Yaw + Turn, BestSide = Side;
            }
        }
    }
    const double R = FMath::DegreesToRadians(Best);
    const FVector Dir(FMath::Cos(R), FMath::Sin(R), 0), Right(-Dir.Y, Dir.X, 0);
    // The riding camera sits at an angle to the horse, so turn the horse until the camera faces Best.
    const double Offset = FRotator::NormalizeAxis(GeorgeRideCameraYaw(Self) - Self.GetActorRotation().Yaw);
    Stand(Self, FVector(Point.x, Point.y, 0) - Dir * GeorgeRideShort + Right * (BestSide * GeorgeRideAside), Best - Offset);
}

void UGeorgeRideProbe::Shoot(AHorseRunner& Self, const AGeorge& George)
{
    using namespace george;
    const State Now = George.GetState();
    const double Clock = AGeorge::ServerNow(*GetWorld());
    if (Elapsed < 8) // the field, the light and the camera settle first
    {
        return;
    }
    if (!FirstShotAt)
    {
        FirstShotAt = Clock;
        Stand(Self, FVector(1050, -330, 0), 0 - FRotator::NormalizeAxis(GeorgeRideCameraYaw(Self) - Self.GetActorRotation().Yaw));
        Shot = TEXT("George-Yard");
        ShootAt = Clock + 2.5;
        return;
    }
    if (!Shot.IsEmpty())
    {
        if (Clock >= ShootAt)
        {
            FScreenshotRequest::RequestScreenshot(Shot, false, false);
            UE_LOG(LogTemp, Display, TEXT("George shot %s chore %d act %d carrying %d"), *Shot, int32(Now.chore), int32(Now.act), int32(Now.carrying));
            Shot.Reset();
            ShootAt = Clock + .4;
        }
        return;
    }
    if (Clock < ShootAt)
    {
        return;
    }
    if (Clock - FirstShotAt > 330)
    {
        UE_LOG(LogTemp, Display, TEXT("George review done with %d shots"), Taken.Num());
        FPlatformMisc::RequestExit(false);
        return;
    }
    const FString Name = FString::Printf(TEXT("George-%s-%s%s"), GeorgeRideChores[int32(Now.chore)], GeorgeRideActs[int32(Now.act)],
                                         Now.act == Act::Walk && Now.carrying != kNothing ? TEXT("-Carrying") : TEXT(""));
    const double Left = duration(Now) - age(Now, Clock);
    if (Taken.Contains(Name) || Left < GeorgeRideSettle + .1)
    {
        return;
    }
    Taken.Add(Name);
    Shot = Name;
    ShootAt = Clock + FMath::Min(Left - .1, GeorgeRideSettle + .5);
    // His front three-quarters.
    Frame(Self, place(Now, ShootAt), Now.yaw + 140);
}
