#include "Features/HorseGaze/HorseGazeProbe.h"
#include "Features/HorseGaze/HorseGaze.h"
#include "Features/RideNaqeeb/RideNaqeeb.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Pasture.h"

namespace
{
// Degrees the posed Head bone points away from straight ahead, about up, as the horse's right.
// Measured from the bones the mesh actually drew, not from the gaze component. Unset without a pose.
TOptional<float> HorseGazeHeadYaw(UNaqeebMesh& Mesh)
{
    // Headless clients normally skip bone refresh when nothing is rendered.
    Mesh.VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    const USkeletalMesh* Model = Mesh.GetSkeletalMeshAsset();
    if (!Model)
        return {};
    const FReferenceSkeleton& Skeleton = Model->GetRefSkeleton();
    const int32 Head = Skeleton.FindBoneIndex(TEXT("Head"));
    const TArray<FTransform>& Posed = Mesh.GetComponentSpaceTransforms();
    if (Head == INDEX_NONE || !Posed.IsValidIndex(Head))
        return {};
    FQuat Rest = FQuat::Identity;
    for (int32 Bone = Head; Bone != INDEX_NONE; Bone = Skeleton.GetParentIndex(Bone))
        Rest = Skeleton.GetRefBonePose()[Bone].GetRotation() * Rest;
    // The model faces -X in component space and the component is turned half round on the horse.
    const FVector Muzzle = (Posed[Head].GetRotation() * Rest.Inverse()).RotateVector(FVector(-1, 0, 0));
    return float(FMath::RadiansToDegrees(FMath::Atan2(-Muzzle.Y, -Muzzle.X)));
}

float HorseGazeDrift(float From, float Yaw)
{
    return FMath::Abs(FMath::FindDeltaAngleDegrees(From, Yaw));
}

FString HorseGazeText(horsegaze::Aim A)
{
    return FString::Printf(TEXT("(%.0f, %.0f)"), A.yaw, A.pitch);
}

// Mouse movement this frame that walks the rider's look toward Want at 240 degrees a second. A fixed
// step per frame would take most of the one-second walk to turn the head at 30 FPS.
FVector2D HorseGazeMouseToward(const UHorseGaze& Gaze, horsegaze::Aim Want, float DeltaTime)
{
    const horsegaze::Aim Now = Gaze.Target();
    const double Most = 240 / horsegaze::kMouseDegrees * DeltaTime;
    return FVector2D(FMath::Clamp((Want.yaw - Now.yaw) / horsegaze::kMouseDegrees, -Most, Most),
                     FMath::Clamp((Want.pitch - Now.pitch) / horsegaze::kMouseDegrees, -Most, Most));
}

constexpr float HorseGazeRightYaw = 60;
// The look starts late enough that the other client has placed this horse, even after a slow boot.
constexpr float HorseGazeLookAt = 2.5f;
constexpr float HorseGazeReleaseAt = 9.5f;
constexpr float HorseGazeEndAt = 11.5f;
} // namespace

void UHorseGazeProbeFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_Client)
        return;
    if (auto* Gaze = World.GetSubsystem<UHorseGazeFeature>())
        Gaze->HoldOnArrival(ArrivalYaw, 0);
    else
        UE_LOG(LogTemp, Error, TEXT("HorseGazeProbe needs the HorseGaze feature"));
}

void UHorseGazeProbe::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    // The base drives clients only. A listen host rides and watches as well.
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    const auto* State = GetWorld()->GetGameState();
    if (!Horse || GetNetMode() != NM_ListenServer || !State || State->PlayerArray.Num() < 2)
        return;
    if (Horse->IsLocallyControlled())
        Drive(*Horse, DeltaTime);
    else
        Watch(*Horse, DeltaTime);
    Elapsed += DeltaTime;
}

void UHorseGazeProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    auto* Gaze = UHorseGaze::Find(&Self);
    if (!Gaze)
    {
        if (Elapsed > 3)
            Fail(TEXT("the rider has no HorseGaze component"));
        return;
    }
    if (!bStarted)
    {
        bStarted = true;
        Self.RequestGait(EHorseGait::Walk);
    }
    else
        Clock += DeltaTime;

    // Walk, trot, canter, gallop and a jump on a straight course while the look is held.
    if (Clock >= 3.5f && Clock < 5)
        Self.RequestGait(EHorseGait::Trot);
    else if (Clock >= 5 && Clock < 6.5f)
        Self.RequestGait(EHorseGait::Canter);
    else if (Clock >= 6.5f)
        Self.RequestGait(EHorseGait::Gallop);
    if (Clock < 10)
        Self.AddMovementInput(FVector::ForwardVector);
    if (Clock >= 8 && Clock < 8.1f)
        Self.Jump();
    else
        Self.StopJumping();

    if (Clock >= HorseGazeLookAt && Clock < HorseGazeReleaseAt)
        Gaze->Scripted = FHorseGazeInput{true, HorseGazeMouseToward(*Gaze, {HorseGazeRightYaw, 0}, DeltaTime)};
    else if (Clock >= HorseGazeReleaseAt && Clock < HorseGazeEndAt)
        Gaze->Scripted = FHorseGazeInput{false, FVector2D::ZeroVector};
    else
        Gaze->Scripted.Reset();

    const float Yaw = Self.GetActorRotation().Yaw;
    if (Clock < .8f)
        Heading = Yaw;
    else
        Drift = FMath::Max(Drift, HorseGazeDrift(Heading, Yaw));
    if (Clock < HorseGazeReleaseAt)
        MostAccepted = FMath::Max(MostAccepted, float(Gaze->Accepted().yaw));
    else if (GoneHome < 0 && Gaze->Accepted() == horsegaze::Aim{} && FMath::Abs(Gaze->Shown().yaw) < 2)
        GoneHome = Clock - HorseGazeReleaseAt;

    if (Clock < HorseGazeEndAt)
        return;
    Gaze->Scripted.Reset();
    const FString Seen = FString::Printf(TEXT("server held %.0f, heading drift %.1f, home after %.2f s"), MostAccepted, Drift, GoneHome);
    if (MostAccepted == HorseGazeRightYaw && Drift <= 2 && GoneHome >= 0 && GoneHome <= 1.5f)
        Pass(TEXT("looked 60 degrees right through every gait and a jump on a straight course, then eased home: ") + Seen);
    else
        Fail(Seen);
}

void UHorseGazeProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    auto* Gaze = UHorseGaze::Find(&Peer);
    auto* Mesh = Peer.FindComponentByClass<UNaqeebMesh>();
    if (!Gaze || !Mesh)
    {
        if (Elapsed > 3)
            Fail(TEXT("the peer has no HorseGaze component or Naqeeb mesh"));
        return;
    }
    if (bFirstSight && Gaze->Placed())
    {
        // The rider has not touched the look yet; this is what a late joiner finds.
        bFirstSight = false;
        bArrived = Gaze->ArrivedLooking();
        ArrivedYaw = Gaze->ArrivalAim().yaw;
        PeerHeading = Peer.GetActorRotation().Yaw;
    }
    const TOptional<float> Turn = HorseGazeHeadYaw(*Mesh);
    if (!Turn)
    {
        if (Elapsed > 3)
            Fail(TEXT("the peer's Naqeeb has no posed Head bone"));
        return;
    }
    const bool bFalling = Peer.GetCharacterMovement()->IsFalling();
    const bool bHeldRight = Gaze->Accepted().yaw >= HorseGazeRightYaw - 1;
    if (!bSawRight)
        LeftTurn = FMath::Min(LeftTurn, *Turn);
    RightTurn = FMath::Max(RightTurn, *Turn);
    if (bHeldRight && *Turn > 40)
    {
        if (!bSawRight)
            PeerHeading = Peer.GetActorRotation().Yaw;
        bSawRight = true;
        if (bFalling)
            bHeldInAir = true;
        else if (Peer.GetVelocity().Size2D() > 100)
            GaitsHeld |= 1 << uint8(Peer.Gait);
    }
    if (bSawRight && !bFalling)
        PeerDrift = FMath::Max(PeerDrift, HorseGazeDrift(PeerHeading, Peer.GetActorRotation().Yaw));

    // Home: the server released and the drawn head has stayed near straight for a second.
    if (bSawRight && Gaze->Accepted() == horsegaze::Aim{} && FMath::Abs(*Turn) < 8)
        HomeFor += DeltaTime;
    else
        HomeFor = 0;
    HomeTurn = *Turn;

    const FString Seen = FString::Printf(
        TEXT("arrived %d at %.0f, drawn head left %.0f right %.0f, gaits 0x%x, in the air %d, heading drift %.1f, last head %.0f"),
        int32(bArrived), ArrivedYaw, LeftTurn, RightTurn, int32(GaitsHeld), int32(bHeldInAir), PeerDrift, HomeTurn);
    if (HomeFor >= 1)
    {
        if (bArrived && ArrivedYaw == UHorseGazeProbeFeature::ArrivalYaw && LeftTurn < -30 && RightTurn >= 45 &&
            GaitsHeld == 0xF && bHeldInAir && PeerDrift <= 3)
            Pass(TEXT("saw the held glance on arrival, the peer's head turned right through every gait and a jump on a straight course, and home again: ") + Seen);
        else
            Fail(Seen);
    }
    else if (Elapsed > 18)
        Fail(TEXT("incomplete: ") + Seen);
}

void UHorseGazeRefusalProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    auto* Gaze = UHorseGaze::Find(&Self);
    auto* PC = Cast<APlayerController>(Self.GetController());
    if (!Gaze || !PC)
    {
        if (Elapsed > 3)
            Fail(TEXT("the rider has no HorseGaze component or controller"));
        return;
    }
    if (!bStarted)
    {
        bStarted = true;
        Self.RequestGait(EHorseGait::Trot);
    }
    else
        Clock += DeltaTime;
    Self.AddMovementInput(FVector::ForwardVector);
    const float Yaw = Self.GetActorRotation().Yaw;
    if (Clock < .8f)
        Heading = Yaw;
    else
        Drift = FMath::Max(Drift, HorseGazeDrift(Heading, Yaw));

    const horsegaze::Aim Got = Gaze->Accepted();
    switch (Step)
    {
    case 0: // An impossible look straight from the network, past the end of the arc.
        if (Clock >= .5f)
        {
            Gaze->ServerAim(170, -90, 0);
            ++Step;
        }
        break;
    case 1:
        if (Clock >= 1.5f)
        {
            Clamped = HorseGazeText(Got);
            Gaze->ServerAim(NAN, 0, 0);
            ++Step;
        }
        break;
    case 2: // An extreme mouse sweep through the ordinary controls.
        if (Clock >= 2.5f)
        {
            Refused = FString::Printf(TEXT("%d '%s' then %s"), Gaze->Refusals, *Gaze->LastRefusal, *HorseGazeText(Got));
            ++Step;
        }
        break;
    case 3:
        Gaze->Scripted = FHorseGazeInput{true, FVector2D(1000, 1000)};
        if (Clock >= 3.5f)
        {
            Swept = HorseGazeText(Got);
            // A menu opens while the button is still held, as the Trail Menu shows the cursor.
            PC->SetShowMouseCursor(true);
            ++Step;
        }
        break;
    case 4:
        Gaze->Scripted = FHorseGazeInput{true, FVector2D(1000, 1000)};
        if (Clock >= 5)
        {
            Menu = FString::Printf(TEXT("%s shown %.1f"), *HorseGazeText(Got), Gaze->Shown().yaw);
            const bool bHome = Got == horsegaze::Aim{} && FMath::Abs(Gaze->Shown().yaw) < 3;
            Gaze->Scripted.Reset();
            PC->SetShowMouseCursor(false);
            ++Step;
            const FString Seen = FString::Printf(TEXT("clamped %s, refused %s, swept %s, menu %s, heading drift %.1f"), *Clamped, *Refused, *Swept, *Menu, Drift);
            if (Clamped == TEXT("(70, -30)") && Refused == TEXT("1 'not a direction' then (70, -30)") && Swept == TEXT("(70, 20)") && bHome && Drift <= 2)
                Pass(TEXT("the server clamped an impossible look, refused a look that is not a direction, a sweep stopped at the arc and a menu sent the head home without turning the horse: ") + Seen);
            else
                Fail(Seen);
        }
        break;
    default:
        break;
    }
    if (Clock > 8 && Step < 5)
        Fail(FString::Printf(TEXT("incomplete at step %d"), Step));
}

void UHorseGazeRefusalProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    auto* Gaze = UHorseGaze::Find(&Peer);
    auto* Mesh = Peer.FindComponentByClass<UNaqeebMesh>();
    if (!Gaze || !Mesh)
    {
        if (Elapsed > 3)
            Fail(TEXT("the peer has no HorseGaze component or Naqeeb mesh"));
        return;
    }
    const TOptional<float> Turn = HorseGazeHeadYaw(*Mesh);
    if (!Turn)
    {
        if (Elapsed > 3)
            Fail(TEXT("the peer's Naqeeb has no posed Head bone"));
        return;
    }
    const horsegaze::Aim Got = Gaze->Accepted();
    MostTurn = FMath::Max(MostTurn, FMath::Abs(*Turn));
    MostAccepted = FMath::Max(MostAccepted, float(FMath::Abs(Got.yaw)));
    bOutOfArc |= FMath::Abs(Got.yaw) > horsegaze::kMaxYaw || Got.pitch > horsegaze::kMaxPitch || Got.pitch < horsegaze::kMinPitch;
    bOutOfArc |= FMath::Abs(*Turn) > horsegaze::kMaxYaw + 10;
    if (Peer.GetVelocity().Size2D() > 100)
    {
        if (!bPeerSeen)
            PeerHeading = Peer.GetActorRotation().Yaw;
        bPeerSeen = true;
        PeerDrift = FMath::Max(PeerDrift, HorseGazeDrift(PeerHeading, Peer.GetActorRotation().Yaw));
    }
    bSawTurn |= *Turn >= 55;
    if (bSawTurn && Got == horsegaze::Aim{} && FMath::Abs(*Turn) < 8)
        HomeFor += DeltaTime;
    else
        HomeFor = 0;

    const FString Seen = FString::Printf(TEXT("most server yaw %.0f, most drawn head %.0f, heading drift %.1f"), MostAccepted, MostTurn, PeerDrift);
    if (bOutOfArc)
        Fail(TEXT("the peer's head left the neck's arc: ") + Seen);
    else if (HomeFor >= 1)
    {
        if (MostAccepted == horsegaze::kMaxYaw && PeerDrift <= 3)
            Pass(TEXT("the peer's head stayed inside the neck's arc, reached its edge and came home on a straight course: ") + Seen);
        else
            Fail(Seen);
    }
    else if (Elapsed > 12)
        Fail(TEXT("incomplete: ") + Seen);
}

void UHorseGazeMouseProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    auto* Gaze = UHorseGaze::Find(&Self);
    auto* PC = Cast<APlayerController>(Self.GetController());
    if (!Gaze || !PC)
    {
        if (Elapsed > 3)
            Fail(TEXT("the rider has no HorseGaze component or controller"));
        return;
    }
    if (!bStarted)
    {
        bStarted = true;
        StartYaw = Self.GetActorRotation().Yaw;
    }
    else
        Clock += DeltaTime;
    auto Edge = [&](float At) { return Clock < At && Clock + DeltaTime >= At; };
    auto Key = [&](FKey Which, EInputEvent Event) { PC->InputKey(FInputKeyEventArgs::CreateSimulated(Which, Event, Event == IE_Pressed ? 1 : 0)); };
    auto MouseX = [&](float Units) { PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::MouseX, IE_Axis, Units, 1)); };

    // Look right with the real button and mouse: three sweeps of 200 pixels, past the end of the arc.
    // Wait until the Trail Menu has finished letting the rider into the arena; it flushes held keys.
    if (Edge(1.5f))
        Key(EKeys::RightMouseButton, IE_Pressed);
    if (Edge(1.7f) || Edge(1.9f) || Edge(2.1f))
        MouseX(200);
    if (Clock >= 1.5f && Clock < 3.5f)
    {
        MostAccepted = FMath::Max(MostAccepted, float(Gaze->Accepted().yaw));
        LookingDrift = FMath::Max(LookingDrift, HorseGazeDrift(StartYaw, Self.GetActorRotation().Yaw));
    }
    if (Edge(3.5f))
        Key(EKeys::RightMouseButton, IE_Released);
    // Released: the same mouse movement steers again.
    if (Edge(4.5f))
        MouseX(250);
    if (!Edge(6.f))
        return;
    const float Turned = HorseGazeDrift(StartYaw, Self.GetActorRotation().Yaw);
    const FString Seen = FString::Printf(TEXT("server look %.0f, turn while looking %.1f, look after release %s, turn after release %.1f"),
        MostAccepted, LookingDrift, *HorseGazeText(Gaze->Accepted()), Turned);
    if (MostAccepted == horsegaze::kMaxYaw && LookingDrift <= .5f && Gaze->Accepted() == horsegaze::Aim{} && Turned >= 20)
        Pass(TEXT("the held right button turned the head without steering, and the mouse steered again after release: ") + Seen);
    else
        Fail(Seen);
}

void UHorseGazeMouseProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    auto* Gaze = UHorseGaze::Find(&Peer);
    if (!Gaze)
    {
        if (Elapsed > 3)
            Fail(TEXT("the peer has no HorseGaze component"));
        return;
    }
    const float Yaw = Peer.GetActorRotation().Yaw;
    if (!bPeerSeen)
    {
        bPeerSeen = true;
        PeerYaw = Yaw;
    }
    if (Gaze->Accepted().yaw >= horsegaze::kMaxYaw)
        bSawLook = true;
    if (bSawLook && Gaze->Accepted().yaw > 0)
        PeerLookingDrift = FMath::Max(PeerLookingDrift, HorseGazeDrift(PeerYaw, Yaw));
    PeerTurn = HorseGazeDrift(PeerYaw, Yaw);
    const FString Seen = FString::Printf(TEXT("saw look %d, turn while looking %.1f, turn %.1f"), int32(bSawLook), PeerLookingDrift, PeerTurn);
    if (bSawLook && Gaze->Accepted() == horsegaze::Aim{} && PeerTurn >= 20)
    {
        if (PeerLookingDrift <= 1)
            Pass(TEXT("the peer looked right without turning, then turned after letting go: ") + Seen);
        else
            Fail(Seen);
    }
    else if (Elapsed > 12)
        Fail(TEXT("incomplete: ") + Seen);
}
