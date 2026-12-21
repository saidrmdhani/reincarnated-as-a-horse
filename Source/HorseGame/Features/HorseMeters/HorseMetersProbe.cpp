#include "Features/HorseMeters/HorseMetersProbe.h"

#include "Features/DateGrove/DateGrove.h"
#include "Features/HorseMeters/HorseMeters.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

namespace
{
constexpr int32 HorseMetersTestHealth = 35; // the first horse's Health
constexpr int32 HorseMetersTestHappiness = 20; // the second horse's Happiness

FString HorseMetersText(int32 Health, int32 Happiness)
{
    return FString::Printf(TEXT("Health %d Happiness %d"), Health, Happiness);
}

// Another player's horse must never carry its values to this client. Empty while all is well.
FString HorseMetersPrivacy(const AHorseRunner& Peer, float Elapsed)
{
    const UHorseMeters* Meters = UHorseMeters::Find(&Peer);
    if (!Meters)
        return Elapsed > 8 ? TEXT("the other horse has no meters") : FString();
    if (Meters->GetHealth() != horsemeters::kUnknown || Meters->GetHappiness() != horsemeters::kUnknown)
        return TEXT("this client received the other player's ") + HorseMetersText(Meters->GetHealth(), Meters->GetHappiness());
    return FString();
}
} // namespace

void UHorseMetersProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UHorseMetersProbe, ExpectHealth);
    DOREPLIFETIME(UHorseMetersProbe, ExpectHappiness);
}

void UHorseMetersProbe::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    // Late join: no handshake. The first horse changes before the second player exists.
    if (bLateJoin && GetOwner()->HasAuthority() && !bApplied)
        ApplyTestData();
    // A listen host rides too (test-server.sh --listen). It holds every horse's values as the
    // server, so it only checks its own horse and skips the privacy watch.
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    const AGameStateBase* State = GetWorld()->GetGameState();
    if (GetNetMode() == NM_ListenServer && Horse && Horse->IsLocallyControlled() && State && State->PlayerArray.Num() >= 2)
    {
        Drive(*Horse, DeltaTime);
        Elapsed += DeltaTime;
    }
}

void UHorseMetersProbe::ServerApplyTestData_Implementation()
{
    ApplyTestData();
}

void UHorseMetersProbe::ApplyTestData()
{
    UHorseMeters* Meters = UHorseMeters::Find(GetOwner());
    if (bApplied || !Meters || !Meters->IsKnown() || Slot == INDEX_NONE)
        return;
    bApplied = true;
    // The expectations come from this table, never from reading the meters back.
    int32 Health = horsemeters::kStartHealth, Happiness = horsemeters::kStartHappiness;
    if (Slot == 0)
        Health = HorseMetersTestHealth;
    else if (Slot == 1 && !bLateJoin)
        Happiness = HorseMetersTestHappiness;
    if (Health != horsemeters::kStartHealth)
        Meters->SetLevel(horsemeters::Meter::Health, Health);
    if (Happiness != horsemeters::kStartHappiness)
        Meters->SetLevel(horsemeters::Meter::Happiness, Happiness);
    ExpectHealth = Health;
    ExpectHappiness = Happiness;
    UE_LOG(LogTemp, Display, TEXT("HorseMetersProbe test data for slot %d (%s): %s"), Slot, *GetOwner()->GetName(),
           *HorseMetersText(Health, Happiness));
}

bool UHorseMetersProbe::Holds(const UHorseMeters& Meters) const
{
    return ExpectHealth >= 0 && Meters.GetHealth() == ExpectHealth && Meters.GetHappiness() == ExpectHappiness;
}

FString UHorseMetersProbe::Describe(const UHorseMeters& Meters) const
{
    return FString::Printf(TEXT("saw %s, expected %s"), *HorseMetersText(Meters.GetHealth(), Meters.GetHappiness()),
                           *HorseMetersText(ExpectHealth, ExpectHappiness));
}

void UHorseMetersProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    const UHorseMeters* Meters = UHorseMeters::Find(&Self);
    const float Waited = Elapsed - StepAt;
    if (!Meters || !Meters->IsKnown())
    {
        if (Elapsed > 10)
            Fail(Meters ? TEXT("the rider's own meters never arrived") : TEXT("the rider's horse has no meters"));
        return;
    }
    switch (Step)
    {
    case 0:
        if (!bLateJoin)
        {
            if (Meters->GetHealth() != horsemeters::kStartHealth || Meters->GetHappiness() != horsemeters::kStartHappiness)
                return Fail(TEXT("did not start at the starting levels: ") +
                            HorseMetersText(Meters->GetHealth(), Meters->GetHappiness()));
            ServerApplyTestData();
        }
        Step = 1;
        StepAt = Elapsed;
        break;
    case 1: // The server's change arrives, and only the expected meter moved.
        if (Holds(*Meters))
        {
            Self.RequestGait(EHorseGait::Gallop);
            Step = 2;
            StepAt = Elapsed;
        }
        else if (Waited > 6)
            Fail(TEXT("the test data never arrived or was reset: ") + Describe(*Meters));
        break;
    default: // Gallop and jump twice; nothing may move either meter.
    {
        if (!Holds(*Meters))
            return Fail(TEXT("a meter changed while riding: ") + Describe(*Meters));
        if (Waited < 4)
            Self.AddMovementInput(Self.GetActorForwardVector());
        const bool bJumpNow = (Waited > 1.2f && Waited < 1.4f) || (Waited > 2.8f && Waited < 3.0f);
        if (bJumpNow)
            Self.Jump();
        else
            Self.StopJumping();
        if (Self.GetCharacterMovement()->IsFalling())
            bLeftGround = true;
        // A late joiner's arrival must not reset this rider either, so keep watching a while.
        if (Waited > 6 && Elapsed > 10)
        {
            if (!bLeftGround)
                return Fail(TEXT("the horse never left the ground"));
            Pass(FString::Printf(TEXT("own meters held at %s through a gallop and jumps"),
                                 *HorseMetersText(Meters->GetHealth(), Meters->GetHappiness())));
        }
    }
    }
}

void UHorseMetersProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    const FString Problem = HorseMetersPrivacy(Peer, Elapsed);
    // Only a failure: a PASS here could end the run before this client's own rider reports.
    if (!Problem.IsEmpty())
        Fail(Problem);
}

void UHorseMetersProbeFeature::HorseReady(AHorseRunner& Horse)
{
    if (auto* Probe = Cast<UHorseMetersProbe>(AddReplicatedComponent(Horse, ProbeClass)))
        Probe->Slot = NextSlot++;
}

void UHorseMetersSteadyProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    const UHorseMeters* Meters = UHorseMeters::Find(&Self);
    if (!Meters || !Meters->IsKnown())
    {
        if (Elapsed > 10)
            Fail(TEXT("the rider's own meters never arrived"));
        return;
    }
    if (Meters->GetHealth() != horsemeters::kStartHealth || Meters->GetHappiness() != horsemeters::kStartHappiness)
        return Fail(FString::Printf(TEXT("a meter moved to %s at %.1f s (gallop %d, jumped %d, ate %d)"),
                                    *HorseMetersText(Meters->GetHealth(), Meters->GetHappiness()), Elapsed,
                                    bGalloped, bJumped, AteAt >= 0));
    bGalloped |= Self.Gait == EHorseGait::Gallop && Self.GetVelocity().Size2D() > 600;
    bJumped |= Self.GetCharacterMovement()->IsFalling();
    const UDateEater* Eater = Self.FindComponentByClass<UDateEater>();
    if (Eater && AteAt < 0 && Eater->GetEatenAt() >= 0)
        AteAt = Elapsed;
    const FString Held = FString::Printf(TEXT("own meters held at %s for %.0f s"),
                                         *HorseMetersText(Meters->GetHealth(), Meters->GetHappiness()), Elapsed);
    if (!Eater)
    {
        if (Elapsed > 10)
            Fail(TEXT("this probe watches the date grove's ride; run it with DateGrove DateGroveProbe"));
        return;
    }
    if (AteAt >= 0 && Elapsed - AteAt > 8)
    {
        if (!bGalloped)
            return Fail(TEXT("the horse ate but never galloped, so riding was not covered"));
        Pass(Held + FString::Printf(TEXT(" through a gallop%s, a date and the dance"), bJumped ? TEXT(", a jump") : TEXT("")));
    }
    else if (Elapsed > 60) // inside test-server.sh's 90 s, which also covers joining
        Fail(TEXT("the date grove is on but this horse never ate"));
}

void UHorseMetersSteadyProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    const FString Problem = HorseMetersPrivacy(Peer, Elapsed);
    // Only a failure: a PASS here could end the run before this client's own rider reports.
    if (!Problem.IsEmpty())
        Fail(Problem);
}
