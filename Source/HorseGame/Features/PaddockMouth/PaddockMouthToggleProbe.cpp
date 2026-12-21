#include "Features/PaddockMouth/PaddockMouthToggleProbe.h"
#include "Features/PaddockMouth/PaddockControls.h"
#include "Features/PaddockMouth/PaddockMouth.h"
#include "Features/PaddockToys/PaddockToys.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

void UPaddockMouthToggleProbeFeature::HorseReady(AHorseRunner& Horse)
{
    Super::HorseReady(Horse);
    if (!Horse.HasAuthority())
        return;
    // Each rider gets one isolated, reachable bale in the built-in arena.
    const FVector At = Horse.GetActorLocation() + Horse.GetActorForwardVector() * 175 - FVector(0, 0, 70);
    const FTransform Home(FRotator::ZeroRotator, At);
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    Params.bDeferConstruction = true;
    if (auto* Toy = Horse.GetWorld()->SpawnActor<APaddockToy>(APaddockToy::StaticClass(), Home, Params))
    {
        Toy->Kind = EPaddockToy::Bale;
        Toy->FinishSpawning(Home);
        if (auto* Probe = Horse.FindComponentByClass<UPaddockMouthToggleProbe>())
            Probe->SetFixture(Toy);
    }
}

void UPaddockMouthToggleProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UPaddockMouthToggleProbe, Samples);
}

void UPaddockMouthToggleProbe::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    const auto* State = GetWorld()->GetGameState();
    if (GetNetMode() == NM_ListenServer && Horse && Horse->IsLocallyControlled() && State && State->PlayerArray.Num() >= 2)
    {
        Drive(*Horse, Delta);
        Elapsed += Delta;
    }
}

void UPaddockMouthToggleProbe::ServerSample_Implementation(uint8 Check)
{
    const auto* Grip = GetOwner()->FindComponentByClass<UPaddockMouth>();
    if (!Grip || Check > 4)
        return;
    const bool Held = Grip->Held() != nullptr;
    const bool Expected = Check == 1 || Check == 3;
    if (Held == Expected)
    {
        // The spring can send the released bale rolling out of reach. Restore
        // this fixture only after the server confirms that nobody holds it.
        if (Check == 2)
        {
            if (!IsValid(Fixture) || Fixture->Holder(0))
                return;
            Fixture->ResetToy();
        }
        Samples |= uint8(1u << Check);
    }
    else
        UE_LOG(LogTemp, Warning, TEXT("Mouth probe sample %d: held %d expected %d; rider %s, fixture %s"),
               int(Check), int(Held), int(Expected), *GetOwner()->GetActorLocation().ToString(),
               IsValid(Fixture) ? *Fixture->GetActorLocation().ToString() : TEXT("missing"));
    GetOwner()->ForceNetUpdate();
}

void UPaddockMouthToggleProbe::Drive(AHorseRunner& Self, float Delta)
{
    if (Stage == 7)
        return;
    if (Elapsed > 25)
        return Fail(FString::Printf(TEXT("mouth toggle stalled in stage %d, samples %d, peer held %d"), Stage, int(Samples), int(bPeerHeld)));
    auto* Mouth = Self.FindComponentByClass<UPaddockMouth>();
    if (!Mouth)
        return;
    auto* PC = CastChecked<APlayerController>(Self.GetController());
    using PaddockControls::EAction;
    const auto& Keys = PaddockControls::Current();
    const FKey Bite = Keys.Get(EAction::Bite), Release = Keys.Get(EAction::Release);
    const auto Key = [PC](FKey K, EInputEvent Event)
    {
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(K, Event, Event == IE_Pressed ? 1 : 0));
    };
    const auto Advance = [this] { ++Stage; Since = Elapsed; bReleased = bSampled = false; };
    const float Age = Elapsed - Since;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        if (*It != &Self)
            if (const auto* Peer = It->FindComponentByClass<UPaddockMouth>(); Peer && Peer->Held())
                bPeerHeld = true;

    switch (Stage)
    {
    case 0:
        if (Elapsed > 1.f)
        {
            Key(Release, IE_Pressed);
            Key(Bite, IE_Pressed);
            Advance();
        }
        break;
    case 1:
        if (Age > .06f && !bReleased)
        {
            Key(Release, IE_Released);
            Key(Bite, IE_Released);
            bReleased = true;
        }
        if (Age > .14f && !bSampled)
        {
            ServerSample(0);
            bSampled = true;
        }
        if (Age > 1.f && (Samples & 1))
        {
            Key(Bite, IE_Pressed);
            Advance();
        }
        break;
    case 2:
        if (Age > .035f && !bReleased)
        {
            Key(Bite, IE_Released);
            bReleased = true;
        }
        if (Age > .06f && !bSampled)
        {
            ServerSample(1);
            bSampled = true;
        }
        if (Age > .12f)
        {
            // This is the critical precondition for the delayed-client case.
            if (!Self.HasAuthority() && Mouth->Held())
                return Fail(TEXT("grip arrived before the second tap; run with -PktLag=150"));
            Key(Bite, IE_Pressed);
            Advance();
        }
        break;
    case 3:
        if (Age > .04f && !bReleased)
        {
            Key(Bite, IE_Released);
            bReleased = true;
        }
        if (Age > .09f && !bSampled)
        {
            ServerSample(2);
            bSampled = true;
        }
        if (Age > 1.f && (Samples & 7) == 7)
        {
            Key(Bite, IE_Pressed);
            Advance();
        }
        break;
    case 4:
        if (Age > .06f && !bReleased)
        {
            Key(Bite, IE_Released);
            bReleased = true;
        }
        if (Age > .12f && !bSampled)
        {
            ServerSample(3);
            bSampled = true;
        }
        if (Age > .8f && (Samples & 15) == 15 && Mouth->Held() && bPeerHeld)
        {
            Key(Release, IE_Pressed);
            Key(Bite, IE_Pressed);
            Advance();
        }
        break;
    case 5:
        if (Age > .06f && !bReleased)
        {
            Key(Release, IE_Released);
            Key(Bite, IE_Released);
            bReleased = true;
        }
        if (Age > .12f && !bSampled)
        {
            ServerSample(4);
            bSampled = true;
        }
        if (Age > 1.f && Samples == 31 && !Mouth->Held())
        {
            Stage = 7;
            Pass(TEXT("release priority and rapid taps before grip replication; server and peer observed the grip"));
        }
        break;
    }
}
