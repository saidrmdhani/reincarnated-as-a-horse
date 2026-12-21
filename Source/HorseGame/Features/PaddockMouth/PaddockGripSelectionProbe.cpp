#include "Features/PaddockMouth/PaddockGripSelectionProbe.h"
#include "Features/PaddockMouth/PaddockControls.h"
#include "Features/PaddockMouth/PaddockMouth.h"
#include "Features/PaddockMouth/PaddockRules.h"
#include "Features/PaddockToys/PaddockToys.h"
#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "InputKeyEventArgs.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

void UPaddockGripSelectionProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UPaddockGripSelectionProbe, Near);
    DOREPLIFETIME(UPaddockGripSelectionProbe, Far);
    DOREPLIFETIME(UPaddockGripSelectionProbe, Role);
    DOREPLIFETIME(UPaddockGripSelectionProbe, Start);
    DOREPLIFETIME(UPaddockGripSelectionProbe, bSetupFailed);
    DOREPLIFETIME(UPaddockGripSelectionProbe, bBothSeen);
    DOREPLIFETIME(UPaddockGripSelectionProbe, bUnavailableReady);
    DOREPLIFETIME(UPaddockGripSelectionProbe, bUnavailableChecked);
}

void UPaddockGripSelectionProbe::Ready_Implementation()
{
    bReady = true;
    TArray<AHorseRunner*> Horses;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
    {
        auto* Probe = It->FindComponentByClass<UPaddockGripSelectionProbe>();
        if (!Probe || !Probe->bReady || Probe->Start || !It->GetPlayerState())
            return;
        Horses.Add(*It);
    }
    if (Horses.Num() != 2)
        return;
    Horses.Sort([](const AHorseRunner& A, const AHorseRunner& B)
    {
        return A.GetPlayerState()->GetPlayerId() < B.GetPlayerState()->GetPlayerId();
    });
    // This probe uses its own isolated arena fixtures, not the Paddock toys.
    bool bUnexpectedToy = false;
    for (TActorIterator<APaddockToy> It(GetWorld()); It; ++It)
        bUnexpectedToy = true;
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    Params.bDeferConstruction = true;
    auto Spawn = [&](FVector Location)
    {
        const FTransform Transform(FRotator::ZeroRotator, Location);
        auto* Toy = GetWorld()->SpawnActor<APaddockToy>(APaddockToy::StaticClass(), Transform, Params);
        if (Toy)
        {
            Toy->Kind = EPaddockToy::Bale;
            Toy->FinishSpawning(Transform);
            // Keep fixtures still while ordinary grip logic runs on the server.
            CastChecked<UBoxComponent>(Toy->GetRootComponent())->SetSimulatePhysics(false);
        }
        return Toy;
    };
    APaddockToy* NearToy = Spawn(FVector(200, 50, 23));
    APaddockToy* FarToy = Spawn(FVector(240, -70, 23));
    const FVector Locations[] = {FVector(0, 0, 90.15), FVector(200, 250, 90.15)};
    const FRotator Rotations[] = {FRotator::ZeroRotator, FRotator(0, -90, 0)};
    for (int32 Index = 0; Index < 2; ++Index)
    {
        auto& Horse = *Horses[Index];
        Horse.GetCharacterMovement()->StopMovementImmediately();
        Horse.SetActorLocationAndRotation(Locations[Index], Rotations[Index], false, nullptr, ETeleportType::TeleportPhysics);
    }
    auto ClearPath = [&](AHorseRunner* Horse, APaddockToy* Toy)
    {
        FCollisionQueryParams Query(SCENE_QUERY_STAT(SelectionProbe), false, Horse);
        Query.AddIgnoredActor(Toy);
        return !GetWorld()->SweepTestByChannel(Horse->GetActorLocation(), Toy->GripPoint(0), FQuat::Identity,
                                                ECC_Pawn, FCollisionShape::MakeSphere(6), Query);
    };
    const FVector Seeker = Horses[0]->GetActorLocation(), Facing = Horses[0]->GetActorForwardVector();
    const bool bValid = !bUnexpectedToy && NearToy && FarToy &&
        Paddock::Reachable(NearToy->GripPoint(0) - Seeker, Facing) &&
        Paddock::Reachable(FarToy->GripPoint(0) - Seeker, Facing) &&
        FVector::DistSquared(Paddock::Mouth(Seeker, Facing), NearToy->GripPoint(0)) <
            FVector::DistSquared(Paddock::Mouth(Seeker, Facing), FarToy->GripPoint(0)) &&
        Paddock::Reachable(NearToy->GripPoint(0) - Horses[1]->GetActorLocation(), Horses[1]->GetActorForwardVector()) &&
        ClearPath(Horses[0], NearToy) && ClearPath(Horses[0], FarToy) && ClearPath(Horses[1], NearToy);
    for (int32 Index = 0; Index < 2; ++Index)
    {
        auto* Probe = Horses[Index]->FindComponentByClass<UPaddockGripSelectionProbe>();
        Probe->Near = NearToy;
        Probe->Far = FarToy;
        Probe->Role = uint8(Index);
        Probe->bSetupFailed = !bValid;
        Probe->Start = GetWorld()->GetTimeSeconds() + 4;
        Horses[Index]->ForceNetUpdate();
    }
}

void UPaddockGripSelectionProbe::ServerSawBoth_Implementation()
{
    auto* Self = CastChecked<AHorseRunner>(GetOwner());
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
    {
        auto* Other = It->FindComponentByClass<UPaddockGripSelectionProbe>();
        if (!Other || Other->Role == Role || Other->Near != Near || Other->Far != Far)
            continue;
        AHorseRunner* Seeker = Role == 0 ? Self : *It;
        AHorseRunner* Holder = Role == 1 ? Self : *It;
        auto* SeekerMouth = Seeker->FindComponentByClass<UPaddockMouth>();
        auto* HolderMouth = Holder->FindComponentByClass<UPaddockMouth>();
        if (Near && Far && SeekerMouth && HolderMouth && Near->Holder(0) == Holder && Far->Holder(0) == Seeker &&
            SeekerMouth->Held() == Far && HolderMouth->Held() == Near)
        {
            bBothSeen = true;
            Self->ForceNetUpdate();
        }
    }
}

void UPaddockGripSelectionProbe::ServerPrepareUnavailable_Implementation()
{
    auto* Seeker = CastChecked<AHorseRunner>(GetOwner());
    auto* Mouth = Seeker->FindComponentByClass<UPaddockMouth>();
    if (Role != 0 || !Near || !Far || !Mouth || Mouth->Held() || Far->Holder(0) || !Near->Holder(0))
        return;
    auto* HolderMouth = Near->Holder(0)->FindComponentByClass<UPaddockMouth>();
    if (!HolderMouth || HolderMouth->Held() != Near ||
        !Paddock::Reachable(Near->GripPoint(0) - Seeker->GetActorLocation(), Seeker->GetActorForwardVector()))
        return;
    Far->SetActorLocation(FVector(1000, -600, 23), false, nullptr, ETeleportType::TeleportPhysics);
    Far->ForceNetUpdate();
    FCollisionQueryParams Query(SCENE_QUERY_STAT(SelectionUnavailable), false, Seeker);
    Query.AddIgnoredActor(Near);
    if (GetWorld()->SweepTestByChannel(Seeker->GetActorLocation(), Near->GripPoint(0), FQuat::Identity,
                                       ECC_Pawn, FCollisionShape::MakeSphere(6), Query))
    {
        bSetupFailed = true;
        Seeker->ForceNetUpdate();
        return;
    }
    bUnavailableReady = true;
    Seeker->ForceNetUpdate();
}

void UPaddockGripSelectionProbe::ServerCheckUnavailable_Implementation()
{
    auto* Seeker = CastChecked<AHorseRunner>(GetOwner());
    auto* Mouth = Seeker->FindComponentByClass<UPaddockMouth>();
    auto* Holder = Near ? Near->Holder(0) : nullptr;
    auto* HolderMouth = Holder ? Holder->FindComponentByClass<UPaddockMouth>() : nullptr;
    if (Role == 0 && bUnavailableReady && Mouth && !Mouth->Held() && Near && Far && Holder && Holder != Seeker &&
        HolderMouth && HolderMouth->Held() == Near && !Far->Holder(0) &&
        !Paddock::Reachable(Far->GripPoint(0) - Seeker->GetActorLocation(), Seeker->GetActorForwardVector()))
    {
        // The probe RPC follows the rider's reliable bite RPC on this actor.
        // Briefly free the fixture and immediately ask the server to bite: the
        // just-processed rejected input must have armed the .25 s cooldown.
        // Restore the friend's claim in this same game-thread call, before a
        // tick or replication can expose the temporary test-only release.
        Near->ReleaseGrip(Holder);
        Mouth->Bite();
        const bool bRejectedInputArrived = !Mouth->Held();
        if (!bRejectedInputArrived)
            Mouth->ReleaseNow();
        const bool bRestored = Near->TakeGrip(0, Holder);
        bUnavailableChecked = bRejectedInputArrived && bRestored && HolderMouth->Held() == Near;
        bSetupFailed |= !bUnavailableChecked;
        Seeker->ForceNetUpdate();
    }
}

void UPaddockGripSelectionProbe::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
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

void UPaddockGripSelectionProbe::Drive(AHorseRunner& Self, float Delta)
{
    if (bDone)
        return;
    if (Elapsed > 25)
        return Fail(FString::Printf(TEXT("grip selection timed out role %d seen %d ready %d checked %d"),
                                    Role, int(bBothSeen), int(bUnavailableReady), int(bUnavailableChecked)));
    if (!bSent)
    {
        bSent = true;
        Ready();
    }
    if (bSetupFailed)
        return Fail(TEXT("server fixture did not have two reachable, clear grips with the occupied grip nearer"));
    if (!Start || Role > 1 || !Near || !Far)
        return;
    AHorseRunner* OtherHorse = nullptr;
    UPaddockGripSelectionProbe* Other = nullptr;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        if (*It != &Self)
            if (auto* Probe = It->FindComponentByClass<UPaddockGripSelectionProbe>(); Probe && Probe->Role < 2)
            {
                OtherHorse = *It;
                Other = Probe;
            }
    auto* Mouth = Self.FindComponentByClass<UPaddockMouth>();
    auto* OtherMouth = OtherHorse ? OtherHorse->FindComponentByClass<UPaddockMouth>() : nullptr;
    if (!Other || !Mouth || !OtherMouth)
        return;
    auto* PC = CastChecked<APlayerController>(Self.GetController());
    const FKey Bite = PaddockControls::Current().Get(PaddockControls::EAction::Bite);
    const FKey Release = PaddockControls::Current().Get(PaddockControls::EAction::Release);
    const auto Key = [PC](FKey K, EInputEvent Event)
    {
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(K, Event, Event == IE_Pressed ? 1 : 0));
    };
    const double Time = GetWorld()->GetGameState()->GetServerWorldTimeSeconds() - Start;
    if (Time < 0)
    {
        Self.RidingInput.Facing = true;
        PC->SetControlRotation(FRotator(0, Role == 0 ? 0 : -90, 0));
        return;
    }
    AHorseRunner* Seeker = Role == 0 ? &Self : OtherHorse;
    AHorseRunner* Holder = Role == 1 ? &Self : OtherHorse;
    UPaddockMouth* SeekerMouth = Role == 0 ? Mouth : OtherMouth;
    UPaddockMouth* HolderMouth = Role == 1 ? Mouth : OtherMouth;
    if (!bPressed && ((Role == 1 && Time > .5) ||
        (Role == 0 && Near->Holder(0) == Holder && HolderMouth->Held() == Near)))
    {
        Key(Bite, IE_Pressed);
        bPressed = true;
        RetryAt = Time;
    }
    if (bPressed && !bReleased && Time > RetryAt + .15)
    {
        Key(Bite, IE_Released);
        bReleased = true;
    }
    if (!bSawBoth && Near->Holder(0) == Holder && Far->Holder(0) == Seeker &&
        SeekerMouth->Held() == Far && HolderMouth->Held() == Near)
    {
        bSawBoth = true;
        ServerSawBoth();
    }
    if (Role == 0 && bBothSeen && Other->bBothSeen)
    {
        if (!bReleasePressed)
        {
            Key(Release, IE_Pressed);
            bReleasePressed = true;
            RetryAt = Time;
        }
        if (!bReleaseReleased && Time > RetryAt + .15)
        {
            Key(Release, IE_Released);
            bReleaseReleased = true;
        }
        if (!bPrepareSent && bReleaseReleased && !Mouth->Held())
        {
            bPrepareSent = true;
            ServerPrepareUnavailable();
        }
        if (bUnavailableReady && Far->GetActorLocation().X > 700 && !bRetryPressed && Time > RetryAt + .6)
        {
            Key(Bite, IE_Pressed);
            bRetryPressed = true;
            RetryAt = Time;
        }
        if (bRetryPressed && !bRetryReleased && Time > RetryAt + .04)
        {
            Key(Bite, IE_Released);
            bRetryReleased = true;
        }
        if (bRetryReleased && !bCheckSent && Time > RetryAt + .10)
        {
            bCheckSent = true;
            ServerCheckUnavailable();
        }
    }
    const UPaddockGripSelectionProbe* SeekerProbe = Role == 0 ? this : Other;
    if (SeekerProbe->bUnavailableChecked && bSawBoth && Near->Holder(0) == Holder &&
        HolderMouth->Held() == Near && !SeekerMouth->Held())
    {
        bDone = true;
        Pass(TEXT("owner and peer saw the free alternative; an unavailable retry preserved the occupied grip"));
    }
}
