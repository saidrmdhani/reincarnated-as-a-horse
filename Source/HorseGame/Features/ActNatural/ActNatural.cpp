#include "Features/ActNatural/ActNatural.h"

#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Features/ConsentingPassengers/ConsentingPassengers.h"
#include "Features/PaddockExpression/PaddockExpression.h"
#include "Features/PaddockMouth/PaddockControls.h"
#include "Features/PaddockMouth/PaddockMouth.h"
#include "Features/Passerby/Passerby.h"
#include "Features/RideNaqeeb/RideNaqeeb.h"
#include "Foundation/RidingMovement.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

void UActNaturalFeature::HorseReady(AHorseRunner& Horse)
{
    AddReplicatedComponent<UActNatural>(Horse);
}

bool FNaturalAct::NetSerialize(FArchive& Ar, UPackageMap*, bool& bOutSuccess)
{
    Ar << Act << Since << Answered;
    if (Ar.IsLoading() && Act > uint8(actnatural::Act::Grazing))
        Act = 0;
    bOutSuccess = !Ar.IsError();
    return true;
}

UActNatural::UActNatural()
{
    PrimaryComponentTick.bCanEverTick = true;
    SetIsReplicatedByDefault(true);
}

void UActNatural::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UActNatural, State);
}

void UActNatural::BeginPlay()
{
    Super::BeginPlay();
    // The horse reads the stick, then this may take the input away, then the horse moves.
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    AddTickPrerequisiteActor(&Horse);
    Horse.GetCharacterMovement()->AddTickPrerequisiteComponent(this);
}

void UActNatural::Set(const actnatural::State& Next)
{
    if (Next == Act())
        return;
    State.Act = uint8(Next.act);
    State.Since = Next.since;
    GetOwner()->ForceNetUpdate();
}

actnatural::Body UActNatural::Look(AHorseRunner& Horse) const
{
    actnatural::Body Body;
    Body.speed = Horse.GetVelocity().Size2D();
    Body.grounded = Horse.GetCharacterMovement()->IsMovingOnGround();
    Body.down = Paddock::Down(Horse);
    if (const auto* Riders = Horse.FindComponentByClass<UConsentingPassengersComponent>())
        Body.carried = Riders->CarrierHorse() != nullptr;
    if (const auto* Mouth = Horse.FindComponentByClass<UPaddockMouth>())
        Body.holding = Mouth->Held() != nullptr;
    if (const auto* Voice = Horse.FindComponentByClass<UPaddockExpressionComponent>())
    {
        Body.calling = Voice->Calling();
        Body.kicking = Voice->Striking();
    }
    return Body;
}

void UActNatural::ServerStart_Implementation(uint32 Epoch, uint8 Request)
{
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    State.Answered = Request;
    Horse.ForceNetUpdate();
    if (Epoch != Paddock::Epoch(Horse) || IsActing())
        return;
    actnatural::State Next = Act();
    const actnatural::Refusal Reason = actnatural::press(Next, Look(Horse), APasserby::ServerNow(*GetWorld()));
    if (Reason != actnatural::Refusal::None)
        return ClientRefused(uint8(Reason));
    // Whatever was in its mouth falls here and stays in the world.
    Paddock::Release(Horse);
    StartEpoch = Epoch;
    Set(Next);
}

void UActNatural::ServerStop_Implementation(uint8 Request)
{
    State.Answered = Request;
    GetOwner()->ForceNetUpdate();
    if (IsActing())
        Set({actnatural::Act::Idle, APasserby::ServerNow(*GetWorld())});
}

void UActNatural::ClientRefused_Implementation(uint8 Reason)
{
    Refused = Reason;
    RefusedUntil = GetWorld()->GetTimeSeconds() + 1.6;
}

void UActNatural::Press()
{
    if (Acting())
        return Stop();
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    RefusedUntil = 0;
    // The horse stops asking for speed at once, unless it can already tell the server will refuse.
    bWanted = actnatural::refusal(Look(Horse)) == actnatural::Refusal::None;
    bHeldMove = !Horse.GetPendingMovementInputVector().IsNearlyZero();
    ServerStart(Paddock::Epoch(Horse), ++Asked);
}

void UActNatural::Stop()
{
    bWanted = false;
    ServerStop(++Asked);
}

void UActNatural::ReadInput(AHorseRunner& Horse, APlayerController& Rider)
{
    const auto Pressed = [&Rider](FKey Key) { return Rider.WasInputKeyJustPressed(Key); };
    const bool bActive = Paddock::InputActive(Horse) && !Paddock::InterruptPressed(Rider);
    if (bActive && (Pressed(PaddockControls::Current().Get(PaddockControls::EAction::ActNatural)) ||
                    (Rider.IsInputKeyDown(EKeys::Gamepad_Special_Left) && Pressed(EKeys::Gamepad_LeftTrigger))))
        Press();
    if (!Acting())
        return;
    // Get-free, a menu or lost focus ends it. The stick that carried the horse here does not count
    // until it is let go. A new push, or a jump, is the rider changing their mind.
    const bool bPushing = !Horse.GetPendingMovementInputVector().IsNearlyZero();
    bHeldMove &= bPushing;
    if (!bActive || (bPushing && !bHeldMove) || Pressed(EKeys::SpaceBar) || Pressed(EKeys::Gamepad_FaceButton_Bottom))
        return Stop();
    Horse.ConsumeMovementInputVector();
    // The rider may look round. The horse keeps its place.
    if (auto* Movement = Cast<URidingMovement>(Horse.GetCharacterMovement()))
    {
        Movement->Steering = 0;
        Movement->FaceController = false;
    }
}

void UActNatural::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    auto& Horse = *CastChecked<AHorseRunner>(GetOwner());
    if (auto* Rider = Cast<APlayerController>(Horse.GetController()); Rider && Rider->IsLocalController())
        ReadInput(Horse, *Rider);
    if (Horse.HasAuthority() && IsActing())
    {
        const double Now = APasserby::ServerNow(*GetWorld());
        actnatural::State Next = Act();
        actnatural::step(Next, Look(Horse), Now);
        if (Paddock::Epoch(Horse) != StartEpoch)
            Next = {actnatural::Act::Idle, Now};
        Set(Next);
    }
    if (GetNetMode() != NM_DedicatedServer && (IsGrazing() || Head.down > 0))
        Animate(Horse, Delta);
}

void UActNatural::Animate(AHorseRunner& Horse, float Delta)
{
    const double Now = APasserby::ServerNow(*GetWorld());
    Head.step(Act(), Now, Delta);
    if (!Visual.IsValid())
    {
        Visual = Horse.FindComponentByClass<UNaqeebMesh>();
        if (!Visual.IsValid())
            return;
        Visual->AddTickPrerequisiteComponent(this);
    }
    if (Model != Visual->GetSkeletalMeshAsset())
    {
        Model = Visual->GetSkeletalMeshAsset();
        Poser = {};
        if (Model)
            Poser.setup(UNaqeebMesh::RestJoints(*Model));
    }
    Visual->SetTurns(TEXT("ActNatural"), Poser.pose(Head.down, Now - Head.since));
}

FString UActNatural::Feedback() const
{
    const bool bGamepad = CastChecked<AHorseRunner>(GetOwner())->RidingInput.Gamepad;
    if (GetWorld()->GetTimeSeconds() < RefusedUntil)
        switch (actnatural::Refusal(Refused))
        {
        case actnatural::Refusal::Down: return TEXT("Get up before you act natural.");
        case actnatural::Refusal::Airborne: return TEXT("Land before you act natural.");
        case actnatural::Refusal::Carried: return TEXT("Leave the ride before you act natural.");
        case actnatural::Refusal::Calling: return TEXT("Finish calling before you act natural.");
        case actnatural::Refusal::Kicking: return TEXT("Finish the kick before you act natural.");
        default: break;
        }
    if (Acting())
        return bGamepad ? FString(TEXT("Acting natural      VIEW + LEFT TRIGGER   Stop"))
                        : FString::Printf(TEXT("Acting natural      %s   Stop"), *PaddockControls::Display(PaddockControls::EAction::ActNatural));
    return {};
}
