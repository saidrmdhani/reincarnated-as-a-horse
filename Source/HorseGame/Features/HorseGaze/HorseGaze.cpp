#include "Features/HorseGaze/HorseGaze.h"
#include "Features/RideNaqeeb/RideNaqeeb.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

namespace
{
const FName HorseGazeSlice(TEXT("HorseGaze"));
// A request the server has not echoed by then is treated as answered.
constexpr float HorseGazeAckSeconds = 1;
} // namespace

UHorseGazeFeature::UHorseGazeFeature()
{
    bEnabledByDefault = true;
}

void UHorseGazeFeature::HorseReady(AHorseRunner& Horse)
{
    AddReplicatedComponent<UHorseGaze>(Horse);
}

FHorseGazeAim FHorseGazeAim::From(horsegaze::Aim In)
{
    const horsegaze::Aim Whole = horsegaze::quantize(In);
    FHorseGazeAim Out;
    Out.Yaw = int8(Whole.yaw);
    Out.Pitch = int8(Whole.pitch);
    return Out;
}

UHorseGaze::UHorseGaze()
{
    PrimaryComponentTick.bCanEverTick = true;
}

UHorseGaze* UHorseGaze::Find(const AActor* Horse)
{
    return Horse ? Horse->FindComponentByClass<UHorseGaze>() : nullptr;
}

void UHorseGaze::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    // The rider sees the server's answer too, so a server hold or clamp reaches it.
    DOREPLIFETIME(UHorseGaze, Aim);
}

void UHorseGaze::BeginPlay()
{
    Super::BeginPlay();
    if (GetOwner()->HasAuthority())
        if (const auto* Feature = GetWorld()->GetSubsystem<UHorseGazeFeature>(); Feature && Feature->ArrivalHold)
            Hold(float(Feature->ArrivalHold->yaw), float(Feature->ArrivalHold->pitch));
}

const TCHAR* UHorseGaze::Refusal(float Yaw, float Pitch)
{
    if (!FMath::IsFinite(Yaw) || !FMath::IsFinite(Pitch))
        return TEXT("not a direction");
    return nullptr;
}

void UHorseGaze::Hold(float YawDegrees, float PitchDegrees)
{
    if (!GetOwner() || !GetOwner()->HasAuthority())
        return;
    if (Refusal(YawDegrees, PitchDegrees))
        return;
    const FHorseGazeAim Next = FHorseGazeAim::From({YawDegrees, PitchDegrees});
    if (Next == Aim)
        return;
    Aim = Next;
    GetOwner()->ForceNetUpdate();
}

void UHorseGaze::HoldToward(const FVector& WorldPoint)
{
    if (!GetOwner())
        return;
    // From the poll, roughly where the eyes are, not the capsule centre.
    const FVector From = GetOwner()->GetActorLocation() + FVector(0, 0, 90);
    const FVector D = WorldPoint - From;
    const horsegaze::Aim Want = horsegaze::toward(GetOwner()->GetActorRotation().Yaw, D.X, D.Y, D.Z);
    Hold(float(Want.yaw), float(Want.pitch));
}

void UHorseGaze::ServerAim_Implementation(float Yaw, float Pitch)
{
    auto* Horse = GetOwner();
    if (const TCHAR* Reason = Refusal(Yaw, Pitch))
    {
        UE_LOG(LogTemp, Display, TEXT("HorseGaze refused %s: %s"), *Horse->GetName(), Reason);
        ClientRefused(Reason);
        return;
    }
    const FHorseGazeAim Next = FHorseGazeAim::From({Yaw, Pitch});
    if (FMath::Abs(Yaw - Next.Yaw) > 1 || FMath::Abs(Pitch - Next.Pitch) > 1)
        UE_LOG(LogTemp, Display, TEXT("HorseGaze clamped %s from (%.0f, %.0f) to (%d, %d)"), *Horse->GetName(), Yaw, Pitch, int32(Next.Yaw), int32(Next.Pitch));
    if (Next != Aim)
    {
        Aim = Next;
        Horse->ForceNetUpdate();
    }
}

void UHorseGaze::ClientRefused_Implementation(const FString& Reason)
{
    LastRefusal = Reason;
    ++Refusals;
    Sent.Reset();
    UE_LOG(LogTemp, Display, TEXT("HorseGaze server refused the look: %s"), *Reason);
}

void UHorseGaze::OnRep_Aim()
{
    if (Sent && *Sent == Aim)
        Sent.Reset();
}

horsegaze::Aim UHorseGaze::Target() const
{
    // The rider shows its own look at once while it holds the button or waits for the server.
    return bHeld || bOwned || Sent ? horsegaze::clampAim(Intent) : Aim.ToAim();
}

void UHorseGaze::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    if (Horse->IsLocallyControlled())
        Steer(*Horse, Delta);
    if (GetNetMode() != NM_DedicatedServer)
        Pose(*Horse, Delta);
}

void UHorseGaze::Steer(AHorseRunner& Horse, float Delta)
{
    auto* PC = Cast<APlayerController>(Horse.GetController());
    FHorseGazeInput Input;
    if (Scripted)
        Input = *Scripted;
    else if (PC)
    {
        Input.bHold = PC->IsInputKeyDown(EKeys::RightMouseButton);
        float X = 0, Y = 0;
        PC->GetInputMouseDelta(X, Y);
        Input.Mouse = FVector2D(X, Y);
        // The engine releases held keys when the window loses focus; this covers a frame between.
        if (FSlateApplication::IsInitialized() && !FSlateApplication::Get().IsActive())
            Input.bHold = false;
    }
    // A menu or the Rebirth Office shows the cursor. Neither may hold a look, scripted or not.
    if (!PC || PC->bShowMouseCursor)
        Input.bHold = false;

    if (Input.bHold)
    {
        // Pick up a look the server is holding instead of snapping to straight ahead.
        if (!bHeld)
            Intent = Target();
        bOwned = true;
        Intent = horsegaze::steer(Intent, Input.Mouse.X, Input.Mouse.Y);
    }
    else
        Intent = {};
    bHeld = Input.bHold;

    // Send whole degrees, at most SendInterval apart; the latest change always goes. A rider who
    // never touches the look leaves a server hold alone.
    SendWait = FMath::Max(0.f, SendWait - Delta);
    SentAge += Delta;
    if (Sent && SentAge > HorseGazeAckSeconds)
        Sent.Reset();
    const FHorseGazeAim Wanted = FHorseGazeAim::From(Intent);
    const FHorseGazeAim Known = Sent ? *Sent : Aim;
    if (bOwned && Wanted != Known && SendWait <= 0)
    {
        Sent = Wanted;
        SentAge = 0;
        SendWait = SendInterval;
        ServerAim(Wanted.Yaw, Wanted.Pitch);
        // A listen server's own horse has its answer already.
        if (Sent && *Sent == Aim)
            Sent.Reset();
    }
    // Released, and the server has or will have straight ahead.
    if (!bHeld && Wanted == (Sent ? *Sent : Aim))
        bOwned = false;
}

void UHorseGaze::Pose(AHorseRunner& Horse, float Delta)
{
    const horsegaze::Aim Want = Target();
    if (!bPlaced)
    {
        // A horse that reaches a late joiner already looking somewhere shows it at once.
        Follow.snap(Want);
        Arrival = Want;
        bPlaced = true;
    }
    else
        Follow.step(Want, Delta);

    if (!Naqeeb)
    {
        // RideNaqeeb registers its mesh when the horse is ready; without it there is no head.
        Naqeeb = Horse.FindComponentByClass<UNaqeebMesh>();
        if (!Naqeeb)
            return;
        Naqeeb->AddTickPrerequisiteComponent(this);
    }
    // The wardrobe can swap in the classic model at any time.
    if (Model != Naqeeb->GetSkeletalMeshAsset())
    {
        Model = Naqeeb->GetSkeletalMeshAsset();
        if (Model && !Poser.setup(UNaqeebMesh::RestJoints(*Model)))
            UE_LOG(LogTemp, Error, TEXT("HorseGaze cannot find Naqeeb's neck, head and ears, so the horse cannot look around"));
    }
    Naqeeb->SetTurns(HorseGazeSlice, Poser.pose(Follow));
}
