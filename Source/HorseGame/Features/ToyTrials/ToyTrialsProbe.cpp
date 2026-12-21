#include "Features/ToyTrials/ToyTrialsProbe.h"
#include "Features/ToyTrials/ToyTrials.h"
#include "Features/ToyTrials/TrialShelf.h"
#include "Features/PaddockMouth/PaddockControls.h"
#include "Features/PaddockMouth/PaddockMouth.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

void UToyTrialsProbeFeature::HorseReady(AHorseRunner& Horse)
{
    Super::HorseReady(Horse);
    if (!Horse.HasAuthority()) return;
    FString Name;
    FParse::Value(FCommandLine::Get(), TEXT("ToyTrial="), Name);
    const auto Trial = toytrials::choice(TCHAR_TO_UTF8(*Name));
    if (Trial != toytrials::Shelf::Bucket && Trial != toytrials::Shelf::Apple) return;
    const FVector At = Horse.GetActorLocation() + Horse.GetActorForwardVector() * 175 - FVector(0,0,70);
    const FTransform Home(FRotator::ZeroRotator, At);
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    Params.bDeferConstruction = true;
    if (auto* Object = Horse.GetWorld()->SpawnActor<ATrialShelfObject>(ATrialShelfObject::StaticClass(), Home, Params))
    {
        Object->Number = int32(Trial);
        Object->FinishSpawning(Home);
        if (auto* Probe = Horse.FindComponentByClass<UToyTrialsProbe>()) Probe->SetFixture(Object);
    }
}

void UToyTrialsProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UToyTrialsProbe, Fixture);
}

void UToyTrialsProbe::ServerRestore_Implementation()
{
    if (IsValid(Fixture) && Fixture->IsEaten()) Fixture->ResetToy();
}

void UToyTrialsProbe::Drive(AHorseRunner& Self, float Delta)
{
    if (Stage == 4) return;
    if (Elapsed > 25.f) return Fail(FString::Printf(TEXT("toy probe stalled at stage %d"), Stage));
    auto* Mouth = Self.FindComponentByClass<UPaddockMouth>();
    if (!Fixture || !Mouth || !Self.FindComponentByClass<UTrialInteractionComponent>()) return;
    auto* PC = Cast<APlayerController>(Self.GetController());
    if (!PC) return;
    const bool Apple = Fixture->Number == int32(toytrials::Shelf::Apple);
    const FKey Bite = PaddockControls::Current().Get(PaddockControls::EAction::Bite);
    const FKey Release = PaddockControls::Current().Get(PaddockControls::EAction::Release);
    auto Key = [PC](FKey K, EInputEvent Event)
    { PC->InputKey(FInputKeyEventArgs::CreateSimulated(K, Event, Event == IE_Pressed ? 1 : 0)); };
    auto Next = [this] { ++Stage; Started = Elapsed; bKeyReleased = false; };
    const float Age = Elapsed - Started;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        if (*It != &Self)
            if (const auto* Peer = It->FindComponentByClass<UToyTrialsProbe>(); Peer && IsValid(Peer->Fixture))
                bSawPeer |= Apple ? Peer->Fixture->IsEaten() : Peer->Fixture->WornBy() == *It;
    switch (Stage)
    {
    case 0:
        if (Elapsed > 1.f) { Key(Bite, IE_Pressed); Next(); }
        break;
    case 1:
        if (Age > .1f && !bKeyReleased) { Key(Bite, IE_Released); bKeyReleased = true; }
        if (Age > .2f && Mouth->Held() == Fixture) { Key(EKeys::Semicolon, IE_Pressed); Next(); }
        break;
    case 2:
        if (Age > .1f && !bKeyReleased) { Key(EKeys::Semicolon, IE_Released); bKeyReleased = true; }
        if (Age > 2.f && bSawPeer && (Apple ? Fixture->IsEaten() : Fixture->WornBy() == &Self))
        {
            if (Apple) ServerRestore(); else Key(Release, IE_Pressed);
            Next();
        }
        break;
    case 3:
        if (Age > .1f && !bKeyReleased) { if (!Apple) Key(Release, IE_Released); bKeyReleased = true; }
        if (Age > .3f && !Fixture->IsEaten() && !Fixture->WornBy() && !Mouth->Held())
        { Stage = 4; Pass(TEXT("held-item use replicated to peer; apple reset or bucket get-free succeeded")); }
        break;
    }
}
