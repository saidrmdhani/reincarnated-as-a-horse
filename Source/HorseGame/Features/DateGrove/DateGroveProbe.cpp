#include "Features/DateGrove/DateGroveProbe.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/DateGrove/DateGrove.h"
#include "Features/RideNaqeeb/RideNaqeeb.h"
#include "Features/DateGrove/GroveRoute.h"
#include "Pasture.h"

namespace
{
constexpr double DanceFor = 6; // seconds from the bite until the rider leaves
} // namespace

void UDateGroveProbe::Next()
{
    ++Step;
    StepAt = Elapsed;
}

void UDateGroveProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    auto* Eater = Self.FindComponentByClass<UDateEater>();
    auto* Mesh = Self.FindComponentByClass<UNaqeebMesh>();
    auto* Grove = ADateGrove::Find(GetWorld());
    if (!Eater || !Mesh || !Grove)
    {
        if (Elapsed > 5)
            Fail(TEXT("the rider has no eater, Naqeeb mesh or grove"));
        return;
    }
    const FVector Tray = Grove->GetActorLocation();
    const double Waited = Elapsed - StepAt;
    switch (Step)
    {
    case 0:
    {
        const AHorseRunner* Peer = nullptr;
        for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
            if (*It != &Self)
                Peer = *It;
        if (!Peer)
            return;
        // One rider comes in along the open side and the other between the two palms on +Y.
        Side = Self.GetActorLocation().Y < Peer->GetActorLocation().Y ? FVector(-1, 0, 0) : FVector(0, 1, 0);
        Eater->PressEat();
        if (Eater->LastRefusal != TEXT("No dates in reach") || Eater->bServerRefused)
            return Fail(FString::Printf(TEXT("far from the tray the client said '%s'"), *Eater->LastRefusal));
        Eater->LastRefusal.Reset();
        Eater->ServerEat(); // skip the client's own check
        Self.RequestGait(EHorseGait::Gallop);
        Next();
        break;
    }
    case 1: // Line up 8 m out.
    {
        // Follow the bridge and trail through the cabins before lining up in the clearing.
        const FVector At = Self.GetActorLocation();
        const auto Aim = GetWorld()->GetMapName() == TEXT("PineTrail") ? dategrove::valleyAim(At.X, Tray.X, Side.Y > 0) : std::nullopt;
        if (Aim)
        {
            Self.AddMovementInput((FVector(Aim->x, Aim->y, 0) - At).GetSafeNormal2D());
            if (Waited > 25)
                Fail(FString::Printf(TEXT("stuck on the trail at %s"), *At.ToString()));
            return;
        }
        const FVector Way = (Tray + Side * 800 - Self.GetActorLocation()).GetSafeNormal2D();
        Self.AddMovementInput(Way);
        if (FVector::Dist2D(Self.GetActorLocation(), Tray + Side * 800) < 150)
        {
            Self.RequestGait(EHorseGait::Walk);
            Next();
        }
        else if (Waited > 25)
            Fail(FString::Printf(TEXT("never reached the grove from %s"), *At.ToString()));
        break;
    }
    case 2: // Walk up until the dates are in reach, then stand.
    {
        const FVector Muzzle = Self.GetActorLocation() + Self.GetActorForwardVector() * dategrove::kMuzzleAhead;
        if (FVector::Dist2D(Muzzle, Tray) > dategrove::kReach - 8)
            Self.AddMovementInput((Tray - Self.GetActorLocation()).GetSafeNormal2D());
        else if (Self.GetVelocity().Size2D() < 5)
        {
            if (!Eater->bServerRefused || Eater->LastRefusal != TEXT("No dates in reach"))
                return Fail(FString::Printf(TEXT("the server answered a distant bite with '%s'"), *Eater->LastRefusal));
            Eater->PressEat();
            Next();
        }
        if (Waited > 25)
            Fail(FString::Printf(TEXT("the muzzle stopped %.0f cm from the tray"), FVector::Dist2D(Muzzle, Tray)));
        break;
    }
    case 3: // The server agrees, and a second bite has to wait.
        if (Eater->GetEatenAt() >= 0)
        {
            Eater->PressEat();
            if (Eater->LastRefusal != TEXT("Finish your dance first"))
                return Fail(FString::Printf(TEXT("a second bite was answered with '%s'"), *Eater->LastRefusal));
            Next();
        }
        else if (Waited > 3)
            Fail(FString::Printf(TEXT("the bite never came back from the server: '%s'"), *Eater->LastRefusal));
        break;
    case 4: // Dance, then leave in the middle of it.
        if (Waited < DanceFor)
        {
            if (Waited > 3 && !Mesh->Turns.Contains(TEXT("DateGrove")))
                Fail(TEXT("the horse ate but does not dance"));
            return;
        }
        Next();
        break;
    default:
        Self.AddMovementInput(Side);
        if (Eater->GetEatenAt() < 0 && !Mesh->Turns.Contains(TEXT("DateGrove")) && FVector::Dist2D(Self.GetActorLocation(), Tray) > 350)
            Pass(TEXT("refused from afar and while busy, ate, danced and rode off"));
        else if (Waited > 8)
            Fail(FString::Printf(TEXT("could not leave: eaten at %.1f, %d slices still turning bones, %.0f cm from the tray"),
                                 Eater->GetEatenAt(), Mesh->Turns.Num(), FVector::Dist2D(Self.GetActorLocation(), Tray)));
    }
}

void UDateGroveProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    auto* Eater = Peer.FindComponentByClass<UDateEater>();
    auto* Mesh = Peer.FindComponentByClass<UNaqeebMesh>();
    if (!Eater || !Mesh)
    {
        if (Elapsed > 5)
            Fail(TEXT("the peer has no eater or Naqeeb mesh"));
        return;
    }
    // Headless clients normally skip bone refresh when nothing is rendered.
    Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    const bool bDancing = Eater->GetEatenAt() >= 0 && Peer.GetVelocity().Size2D() < 1 && Mesh->Turns.Contains(TEXT("DateGrove"));
    if (bDancing)
    {
        // The last walking pose takes a moment to blend out.
        Danced += DeltaTime;
        if (Danced < 1)
            return;
        Hips += Mesh->GetSocketTransform(TEXT("Pelvis"), RTS_Component).GetLocation();
        Hoof += Mesh->GetSocketTransform(TEXT("Hoof_F_L"), RTS_Component).GetLocation();
    }
    else if (Hips.IsValid && Eater->GetEatenAt() < 0 && !Mesh->Turns.Contains(TEXT("DateGrove")))
    {
        const double Sway = Hips.GetSize().Y, Slide = Hoof.GetSize().Size();
        if (Sway > 12 && Slide < 2)
            Pass(FString::Printf(TEXT("the peer's hips swayed %.0f cm over a hoof that moved %.1f cm, then it rode off"), Sway, Slide));
        else
            Fail(FString::Printf(TEXT("the peer's hips swayed %.0f cm and its hoof moved %.1f cm"), Sway, Slide));
    }
    if (Elapsed > 75)
        Fail(TEXT("never saw the peer finish a dance"));
}
