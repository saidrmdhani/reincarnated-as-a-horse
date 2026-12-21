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
// Retry the latest owned look if a request was dropped by the server's budget.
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
    // A dedicated server only answers requests and holds; it draws nothing.
    if (GetNetMode() == NM_DedicatedServer)
        SetComponentTickEnabled(false);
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
    FHorseGazeAim Next = FHorseGazeAim::From({YawDegrees, PitchDegrees});
    if (Next == Aim)
        return;
    Next.Seq = Aim.Seq;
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

void UHorseGaze::ServerAim_Implementation(float Yaw, float Pitch, uint8 Seq)
{
    auto* Horse = GetOwner();
    // A rider sends at most 15 a second. Drop a flood rather than answer it.
    const double Now = GetWorld()->GetTimeSeconds();
    Budget = FMath::Min(ServerBudget, Budget + float(Now - BudgetTime) * ServerBudget);
    BudgetTime = Now;
    if (Budget < 1)
    {
        UE_LOG(LogTemp, Verbose, TEXT("HorseGaze dropped a request from %s: too many looks"), *Horse->GetName());
        return;
    }
    Budget -= 1;
    if (const TCHAR* Reason = Refusal(Yaw, Pitch))
    {
        UE_LOG(LogTemp, Display, TEXT("HorseGaze refused %s: %s"), *Horse->GetName(), Reason);
        ClientRefused(Reason);
        return;
    }
    FHorseGazeAim Next = FHorseGazeAim::From({Yaw, Pitch});
    if (FMath::Abs(Yaw - Next.Yaw) > 1 || FMath::Abs(Pitch - Next.Pitch) > 1)
        UE_LOG(LogTemp, Display, TEXT("HorseGaze clamped %s from (%.0f, %.0f) to (%d, %d)"), *Horse->GetName(), Yaw, Pitch, int32(Next.Yaw), int32(Next.Pitch));
    Next.Seq = Seq;
    if (Next != Aim || Next.Seq != Aim.Seq)
    {
        Aim = Next;
        Horse->ForceNetUpdate();
    }
}

void UHorseGaze::ClientRefused_Implementation(const FString& Reason)
{
    LastRefusal = Reason;
    ++Refusals;
    bWaiting = false;
    UE_LOG(LogTemp, Display, TEXT("HorseGaze server refused the look: %s"), *Reason);
}

void UHorseGaze::OnRep_Aim()
{
    if (bWaiting && Aim.Seq == SentSeq)
        bWaiting = false;
}

horsegaze::Aim UHorseGaze::Target() const
{
    // The rider shows its own look at once while it holds the button or waits for the server.
    return bHeld || bOwned || bWaiting ? horsegaze::clampAim(Intent) : Aim.ToAim();
}

void UHorseGaze::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    if (Horse->IsLocallyControlled())
        Steer(*Horse, Delta);
    else
        ClearLocalControl();
    if (GetNetMode() != NM_DedicatedServer)
        Pose(*Horse, Delta);
}

void UHorseGaze::UpdateIntent(const FHorseGazeInput& Input)
{
    if (Input.bHold)
    {
        // A quick re-press can arrive before the pending release was sent.
        // Keep LastSent until the server actually receives a new request.
        if (!bHeld && !bOwned)
        {
            // Pick up a look the server is holding instead of snapping to straight ahead.
            Intent = Target();
            LastSent = FHorseGazeAim::From(Intent);
        }
        else if (!bWaiting && Aim != LastSent)
        {
            // The server held a new look while the button was down. Carry on from it.
            Intent = Aim.ToAim();
            LastSent = Aim;
        }
        bOwned = true;
        Intent = horsegaze::steer(Intent, Input.Mouse.X, Input.Mouse.Y);
    }
    else
        Intent = {};
    bHeld = Input.bHold;
}

void UHorseGaze::ClearLocalControl()
{
    if (AActor* Previous = InputSource.Get())
        RemoveTickPrerequisiteActor(Previous);
    InputSource.Reset();
    bHeld = bOwned = bWaiting = false;
    Intent = {};
    LastSent = {};
    SendWait = SentAge = 0;
}

bool UHorseGaze::PrepareRequest(const FHorseGazeInput& Input, float Delta, FHorseGazeAim& Wanted)
{
    SendWait = FMath::Max(0.f, SendWait - Delta);
    SentAge += Delta;
    UpdateIntent(Input);
    Wanted = FHorseGazeAim::From(Intent);

    // Retry only the current owned state. A release remains owned until echoed, so a dropped
    // final neutral request cannot leave the server and other players looking sideways forever.
    const bool bRetry = bWaiting && SentAge >= HorseGazeAckSeconds;
    if (!bOwned || SendWait > 0 || (Wanted == LastSent && !bRetry))
        return false;
    LastSent = Wanted;
    SentSeq = uint8(SentSeq + 1);
    bWaiting = true;
    SentAge = 0;
    SendWait = SendInterval;
    return true;
}

void UHorseGaze::FinishRelease(const FHorseGazeAim& Wanted)
{
    if (!bHeld && !bWaiting && Wanted == LastSent)
        bOwned = false;
}

void UHorseGaze::Steer(AHorseRunner& Horse, float Delta)
{
    auto* PC = Cast<APlayerController>(Horse.GetController());
    if (!PC)
    {
        ClearLocalControl();
        return;
    }
    // Read the mouse after the controller has processed this frame's input.
    if (InputSource != PC)
    {
        ClearLocalControl();
        InputSource = PC;
        AddTickPrerequisiteActor(PC);
    }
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
    if (PC->bShowMouseCursor)
        Input.bHold = false;

    FHorseGazeAim Wanted;
    if (PrepareRequest(Input, Delta, Wanted))
    {
        ServerAim(Wanted.Yaw, Wanted.Pitch, SentSeq);
        // A listen server's own horse has its answer already.
        if (Horse.HasAuthority() && Aim.Seq == SentSeq && Aim == Wanted)
            bWaiting = false;
    }
    FinishRelease(Wanted);
}

void UHorseGaze::Pose(AHorseRunner& Horse, float Delta)
{
    const horsegaze::Aim Want = Target();
    if (!bPlaced)
    {
        // A horse that reaches a late joiner already looking somewhere shows it at once.
        Follow.snap(Want);
        // What this peer actually shows on its first frame: the held look, not an ease toward it.
        Arrival = Follow.shown();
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
