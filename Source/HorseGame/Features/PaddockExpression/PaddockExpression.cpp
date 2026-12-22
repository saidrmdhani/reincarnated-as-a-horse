#include "Features/PaddockExpression/PaddockExpression.h"
#include "Features/ActNatural/ActNatural.h"
#include "Features/GameFeelFeedback/GameFeelFeedback.h"

#include "Components/AudioComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Features/PaddockExpression/Whinny.h"
#include "Features/BreakawayRope/BreakawayRope.h"
#include "Features/ToyTrials/ToyTrials.h"
#include "Features/PaddockFlop/PaddockFlop.h"
#include "Features/PaddockMouth/PaddockMouth.h"
#include "Features/PaddockMouth/PaddockControls.h"
#include "Features/PaddockToys/PaddockToys.h"
#include "Features/Passerby/Passerby.h"
#include "Features/RideNaqeeb/RideNaqeeb.h"
#include "Features/Weather/Soundscape.h"
#include "Foundation/LowPolyMesh.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"
#include "Net/UnrealNetwork.h"
#include "Misc/App.h"
#include "Pasture.h"
#include "ProceduralMeshComponent.h"
#include "Sound/SoundWaveProcedural.h"

namespace
{
TAutoConsoleVariable<float> NeighVolume(TEXT("paddock.NeighVolume"), .8f, TEXT("Local horse calls, 0 silent to 1 full volume."));
constexpr double KickInterval = 1.25;
constexpr double BreathLimit = 3.0;
constexpr double CallInterval = .6;
}

void UPaddockExpressionFeature::HorseReady(AHorseRunner& Horse)
{
    AddReplicatedComponent<UPaddockExpressionComponent>(Horse);
}

UPaddockExpressionComponent::UPaddockExpressionComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
}

void UPaddockExpressionComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UPaddockExpressionComponent, Gaze);
    DOREPLIFETIME(UPaddockExpressionComponent, Inhale);
    DOREPLIFETIME(UPaddockExpressionComponent, StrikeStart);
}

void UPaddockExpressionComponent::SetGaze(int8 Side) { ServerGaze(Side, Paddock::Epoch(*CastChecked<AHorseRunner>(GetOwner()))); }
void UPaddockExpressionComponent::BeginCall() { ServerBreath(true, false, Paddock::Epoch(*CastChecked<AHorseRunner>(GetOwner()))); }
void UPaddockExpressionComponent::CancelCall() { ServerBreath(false, false, Paddock::Epoch(*CastChecked<AHorseRunner>(GetOwner()))); }
void UPaddockExpressionComponent::FinishCall() { ServerBreath(false, true, Paddock::Epoch(*CastChecked<AHorseRunner>(GetOwner()))); }
void UPaddockExpressionComponent::Kick() { ServerKick(Paddock::Epoch(*CastChecked<AHorseRunner>(GetOwner()))); }

bool UPaddockExpressionComponent::Calling() const
{
    return Inhale >= 0 || GetWorld()->GetTimeSeconds() - LocalRelease < whinny::seconds(VoiceStrength);
}

bool UPaddockExpressionComponent::Striking() const
{
    const double Age = APasserby::ServerNow(*GetWorld()) - StrikeStart;
    return StrikeStart >= 0 && Age >= 0 && Age < passerby::kKickSeconds;
}

void UPaddockExpressionComponent::ResetActions()
{
    if (!GetOwner()->HasAuthority())
        return;
    PendingStrike = false;
    Gaze = 0;
    Inhale = -1;
    StrikeStart = -10;
    GetOwner()->ForceNetUpdate();
}

void UPaddockExpressionComponent::ReadInput(AHorseRunner& Horse)
{
    auto* PC = Cast<APlayerController>(Horse.GetController());
    if (!PC || !PC->IsLocalController())
        return;
    using PaddockControls::EAction;
    const auto& Keys = PaddockControls::Current();
    const FKey Call = Keys.Get(EAction::Call);
    const bool Modifier = PC->IsInputKeyDown(EKeys::Gamepad_Special_Left) && Horse.FindComponentByClass<UBreakawayRopeComponent>();
    const bool ToyModifier = PC->IsInputKeyDown(EKeys::Gamepad_Special_Left) && Horse.FindComponentByClass<UTrialInteractionComponent>();
    const bool NaturalModifier = PC->IsInputKeyDown(EKeys::Gamepad_Special_Left) && Horse.FindComponentByClass<UActNatural>();
    const bool Active = Paddock::InputActive(Horse) && !Paddock::Down(Horse) && !Paddock::InterruptPressed(*PC);
    const int8 Side = Active ? int8(int(PC->IsInputKeyDown(Keys.Get(EAction::LookRight)) || (!ToyModifier && PC->IsInputKeyDown(EKeys::Gamepad_RightTrigger))) -
                                    int(PC->IsInputKeyDown(Keys.Get(EAction::LookLeft)) || (!NaturalModifier && PC->IsInputKeyDown(EKeys::Gamepad_LeftTrigger)))) : 0;
    if (KeySide != Side)
    {
        KeySide = Side;
        SetGaze(Side);
    }
    if (Active && !KeyHeld && (PC->WasInputKeyJustPressed(Call) || (!Modifier && PC->WasInputKeyJustPressed(EKeys::Gamepad_LeftShoulder))))
    {
        BeginCall();
        KeyHeld = true;
    }
    if (KeyHeld && (!Active || (!PC->IsInputKeyDown(Call) && (Modifier || !PC->IsInputKeyDown(EKeys::Gamepad_LeftShoulder)))))
    {
        // A flushed press without a real release is a cancelled breath.
        if (Active && (PC->WasInputKeyJustReleased(Call) || PC->WasInputKeyJustReleased(EKeys::Gamepad_LeftShoulder)))
            FinishCall();
        else
            CancelCall();
        KeyHeld = false;
    }
    if (Active && (PC->WasInputKeyJustPressed(Keys.Get(EAction::Kick)) || (!Modifier && PC->WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Top))))
        Kick();
}

void UPaddockExpressionComponent::ServerGaze_Implementation(int8 Side, uint32 Epoch)
{
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    if (Epoch == Paddock::Epoch(Horse))
        Gaze = Paddock::Down(Horse) ? 0 : FMath::Clamp<int8>(Side, -1, 1);
}

void UPaddockExpressionComponent::ServerBreath_Implementation(bool Start, bool Commit, uint32 Epoch)
{
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    if (Epoch != Paddock::Epoch(Horse))
        return;
    const double Now = GetWorld()->GetTimeSeconds();
    if (Start)
    {
        if (Inhale < 0 && !Paddock::Down(Horse) && Now - LastCall >= CallInterval && Now - StrikeStart >= passerby::kKickSeconds)
            Inhale = Now;
        return;
    }
    const double Began = Inhale;
    Inhale = -1;
    if (!Commit || Began < 0 || Now - Began > BreathLimit || Paddock::Down(Horse))
        return;
    LastCall = Now;
    Paddock::Release(Horse);
    CallReleased(whinny::charge(Now - Began));
}

void UPaddockExpressionComponent::CallReleased_Implementation(float Strength)
{
    // Never replay an old sound from the initial property bunch on a late join.
    ++Releases;
    LocalRelease = GetWorld()->GetTimeSeconds();
    VoiceStrength = Strength;
    if (GetNetMode() != NM_DedicatedServer && FApp::CanEverRender())
        PlayCall(Strength);
}

void UPaddockExpressionComponent::ServerKick_Implementation(uint32 Epoch)
{
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    const double Now = GetWorld()->GetTimeSeconds();
    if (Epoch != Paddock::Epoch(Horse) || Paddock::Down(Horse) || Now - StrikeStart < KickInterval || Calling())
    {
        KickRefused();
        return;
    }
    StrikeStart = Now;
    PendingStrike = true;
    Horse.ForceNetUpdate();
}

void UPaddockExpressionComponent::KickRefused_Implementation()
{
    LastRefusal = GetWorld()->GetTimeSeconds();
}

void UPaddockExpressionComponent::Contact_Implementation(bool Hit)
{
    ++Contacts;
    Hits += Hit ? 1 : 0;
    LastContact = GetWorld()->GetTimeSeconds();
    Connected = Hit;
    if (Hit)
    {
        const auto* Horse = CastChecked<AHorseRunner>(GetOwner());
        const FVector Feet = Horse->GetActorLocation() - FVector::UpVector * Horse->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        USoundscape::KickContact(GetWorld(), Feet - Horse->GetActorForwardVector() * 120. + FVector::UpVector * 67.);
        if (auto* Feedback = GetOwner()->FindComponentByClass<UGameFeelFeedback>())
            Feedback->KickContact();
    }
}

bool UPaddockExpressionComponent::Strike(AHorseRunner& Horse)
{
    // A single sweep from inside the hindquarters. The first blocking surface owns the strike,
    // even if that surface is a wall or a rider who did not consent.
    const FVector Back = -Horse.GetActorForwardVector();
    const FVector Feet = Horse.GetActorLocation() - FVector::UpVector * Horse.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    const FVector Start = Feet + FVector::UpVector * 67.;
    FHitResult Impact;
    if (!GetWorld()->SweepSingleByChannel(Impact, Start, Start + Back * 219., FQuat::Identity, ECC_Pawn,
                                          FCollisionShape::MakeSphere(43), FCollisionQueryParams(TEXT("RearHoof"), false, &Horse)) ||
        Impact.bStartPenetrating || FVector::DotProduct(Impact.ImpactPoint - Start, Back) < 30.)
        return false;
    if (auto* Toy = Cast<APaddockToy>(Impact.GetActor()))
    {
        Toy->Kick((Back + FVector::UpVector * .34).GetSafeNormal() * 13000., Impact.ImpactPoint);
        return true;
    }
    if (auto* Rider = Cast<AHorseRunner>(Impact.GetActor()))
        if (auto* Flop = Rider->FindComponentByClass<UPaddockFlop>())
            return Flop->IsLaunchReady() ? Flop->TryLaunch(&Horse, Back) : Flop->TryNudge(&Horse, Back);
    return false;
}

void UPaddockExpressionComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    ReadInput(Horse);
    const double Now = APasserby::ServerNow(*GetWorld());
    if (Horse.HasAuthority())
    {
        if (Paddock::Down(Horse) && (Gaze || Inhale >= 0 || StrikeStart >= 0))
            ResetActions();
        if (Inhale >= 0 && Now - Inhale > BreathLimit)
            Inhale = -1;
        if (PendingStrike && Now - StrikeStart >= passerby::kStrike)
        {
            PendingStrike = false;
            Contact(Strike(Horse));
        }
    }
    if (GetNetMode() != NM_DedicatedServer && FApp::CanEverRender())
        Animate(Delta, Now);
}

void UPaddockExpressionComponent::PlayCall(float Strength)
{
    const float Volume = FMath::Clamp(NeighVolume.GetValueOnGameThread(), 0.f, 1.f);
    if (Voice)
        Voice->Stop();
    if (Volume <= 0)
        return;
    if (!Voice)
    {
        Voice = NewObject<UAudioComponent>(GetOwner());
        Voice->SetAutoActivate(false);
        Voice->SetupAttachment(GetOwner()->GetRootComponent());
        Voice->SetRelativeLocation(FVector(142, 0, 63));
        Voice->bStopWhenOwnerDestroyed = true;
        Voice->bAllowSpatialization = true;
        FSoundAttenuationSettings Settings;
        Settings.bSpatialize = true;
        Settings.bAttenuate = true;
        Settings.AttenuationShapeExtents = FVector(450, 0, 0);
        Settings.FalloffDistance = 3300;
        Voice->SetOverrideAttenuation(true);
        Voice->SetAttenuationOverrides(Settings);
        Voice->RegisterComponent();
    }
    auto* Wave = NewObject<USoundWaveProcedural>(Voice);
    Wave->SetSampleRate(whinny::Rate);
    Wave->NumChannels = 1;
    Wave->Duration = float(whinny::seconds(Strength));
    const APlayerState* Rider = CastChecked<AHorseRunner>(GetOwner())->GetPlayerState();
    const double Tuning = Rider ? .89 + .067 * (Rider->GetPlayerId() & 3) : 1.;
    const auto Samples = whinny::voice(Strength, Tuning, Releases);
    Wave->QueueAudio(reinterpret_cast<const uint8*>(Samples.data()), int32(Samples.size() * sizeof(int16)));
    Voice->SetSound(Wave);
    Voice->SetVolumeMultiplier(Volume * Volume * (.52f + .48f * Strength));
    Voice->Play();
}

namespace
{
// A dark lower lip and the warm plane inside the mouth. The source rig has no jaw bone.
lowpoly::Shape LowerLip()
{
    using namespace lowpoly;
    Shape S;
    tube(S, {0, 0, -4}, 4, {0, 0, 0}, 8, 8, 22.5, paint(0x3d2727));
    tube(S, {0, 0, 0}, 8, {0, 0, 1.2}, 6, 8, 22.5, paint(0x201621), true);
    tube(S, {0, 0, 1.2}, 4.5, {0, 0, 1.8}, 3, 8, 22.5, paint(0xb96562), true);
    return S;
}

// A small broken cloud, largest at the leading edge.
lowpoly::Shape Exhale()
{
    using namespace lowpoly;
    Shape S;
    for (Vec Centre : {Vec{-7, 0, 1}, Vec{4, -4, -1}, Vec{8, 3, 0}})
    {
        const double R = Centre.x < 0 ? 8 : 5;
        tube(S, Centre - Vec{0, 0, R}, .1, Centre, R, 5, 12, paint(0xbfd5db));
        tube(S, Centre, R, Centre + Vec{0, 0, R}, .1, 5, 12, paint(0xfbf5dc), true);
    }
    return S;
}
}

void UPaddockExpressionComponent::Animate(float Delta, double Now)
{
    const double LocalNow = GetWorld()->GetTimeSeconds();
    const double Since = LocalNow - LocalRelease;
    const double Duration = whinny::seconds(VoiceStrength);
    if (Voice && Voice->IsPlaying() && Since > Duration + .16)
        Voice->Stop();
    if (!HorseMesh)
    {
        HorseMesh = GetOwner()->FindComponentByClass<UNaqeebMesh>();
        if (!HorseMesh)
            return;
        HorseMesh->AddTickPrerequisiteComponent(this);
        Caption = APasserby::MakeLine(*GetOwner(), 21, FColor(255, 218, 138));
        Caption->SetRelativeLocation(FVector(0, 0, 197));
    }

    if (Model != HorseMesh->GetSkeletalMeshAsset())
    {
        Model = HorseMesh->GetSkeletalMeshAsset();
        if (!Model || !Rig.setup(UNaqeebMesh::RestJoints(*Model)))
            return;
        const FReferenceSkeleton& Skeleton = Model->GetRefSkeleton();
        FTransform Head = FTransform::Identity;
        for (int32 I = Skeleton.FindBoneIndex(TEXT("Head")); I != INDEX_NONE; I = Skeleton.GetParentIndex(I))
            Head *= Skeleton.GetRefBonePose()[I];
        HeadBasis = Head.GetRotation().Inverse();
    }
    if (!Model)
        return;
    const double KickAge = Now - StrikeStart;
    const bool Striking = KickAge >= 0 && KickAge < passerby::kKickSeconds;
    const bool CallingOut = Since >= 0 && Since < Duration;
    const double Charge = Inhale >= 0 ? whinny::charge(Now - Inhale) : 0;
    const double Mouth = CallingOut ? FMath::Sin(UE_DOUBLE_PI * Since / Duration) * (.84 + .16 * FMath::Sin(47 * Since)) : 0.;
    const double Lift = 11 * (1 + VoiceStrength) * Mouth - 5 * Charge;
    Look = FMath::FInterpTo(Look, Striking ? 0.f : float(Gaze), Delta, 10.f);
    Ear = FMath::FInterpTo(Ear, Look, Delta, 16.f);
    std::vector<lowpoly::BoneTurn> Pose;
    if (Striking)
    {
        Pose = Rig.kick(KickAge, 0);
        // The tourist's victory nod belongs to the tourist. Fade into the gait on landing.
        const double Fade = FMath::Clamp((passerby::kKickSeconds - KickAge) / .32, 0., 1.);
        for (auto& Turn : Pose)
        {
            Turn.turn = lowpoly::blend({}, Turn.turn, Fade);
            Turn.shift = Turn.shift * Fade;
            Turn.still *= Fade;
        }
    }
    else if (FMath::Abs(Look) > .001f || FMath::Abs(Ear) > .001f || CallingOut || Inhale >= 0)
    {
        using namespace lowpoly;
        const auto Turn = [&](const TCHAR* Name, double Yaw, double Pitch, double Roll = 0.) {
            const int32 Index = Model->GetRefSkeleton().FindBoneIndex(Name);
            if (Index != INDEX_NONE)
                Pose.push_back({Index, about({0, 0, 1}, Yaw) * about({0, 1, 0}, Pitch) * about({1, 0, 0}, Roll), {}, 0});
        };
        Turn(TEXT("Neck"), 21 * Look, Lift * .4);
        Turn(TEXT("Poll"), 19 * Look, Lift * .24);
        Turn(TEXT("Head"), 13 * Look, Lift * .36, -6 * Look);
        Turn(TEXT("Ear_L"), 12 * Ear, 23 * Charge - 17 * Mouth, 15 * Ear);
        Turn(TEXT("Ear_R"), 12 * Ear, 23 * Charge - 17 * Mouth, 15 * Ear);
    }
    HorseMesh->SetTurns(TEXT("PaddockExpression"), Pose);

    if (CallingOut && !Jaw)
    {
        const auto Part = [&](const lowpoly::Shape& Shape) {
            auto* Mesh = NewObject<UProceduralMeshComponent>(GetOwner());
            Mesh->SetupAttachment(HorseMesh, TEXT("Head"));
            Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Mesh->SetCastShadow(false);
            Mesh->RegisterComponent();
            LowPolyMesh::AddSection(*Mesh, 0, Shape, LowPolyMesh::Paint());
            return Mesh;
        };
        Jaw = Part(LowerLip());
        Breath = Part(Exhale());
    }
    if (Jaw)
    {
        Jaw->SetVisibility(CallingOut);
        Breath->SetVisibility(CallingOut);
        if (CallingOut)
        {
            const double T = Since / Duration;
            Jaw->SetRelativeTransform(FTransform(HeadBasis * FQuat(FVector::RightVector, -.33 - .23 * Mouth),
                HeadBasis.RotateVector(FVector(-27, 0, -34 - 7 * Mouth)), FVector(1.27, 1, 1)));
            const double Size = FMath::Sin(UE_DOUBLE_PI * T) * (.64 + VoiceStrength);
            Breath->SetRelativeTransform(FTransform(HeadBasis, HeadBasis.RotateVector(
                FVector(-43 - 48 * T, 0, -36 + 15 * T * T)), FVector(Size)));
        }
    }
    const char* Line = nullptr;
    if (LocalNow - LastContact < .55)
        Line = Connected ? "THUMP!" : "Whiff...";
    else if (Striking && KickAge < passerby::kStrike)
        Line = "!";
    else if (LocalNow - LastRefusal < .4)
        Line = "Not yet";
    else if (CallingOut)
        Line = VoiceStrength > .5f ? "NE-E-EIGH!" : "Hrr!";
    else if (Inhale >= 0)
        Line = "hhh...";
    APasserby::ShowLine(*Caption, Line);
}
