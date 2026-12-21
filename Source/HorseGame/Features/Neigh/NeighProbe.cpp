#include "Features/Neigh/NeighProbe.h"
#include "Features/Neigh/Neigh.h"
#include "Features/RideNaqeeb/RideNaqeeb.h"
#include "Engine/SkeletalMesh.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "GameFramework/PlayerState.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Pasture.h"

namespace
{
AHorseRunner* NeighOtherHorse(const AHorseRunner& Self)
{
    for (TActorIterator<AHorseRunner> It(Self.GetWorld()); It; ++It)
        if (*It != &Self)
            return *It;
    return nullptr;
}

// The rider who joined first leads; the other follows. Both clients agree.
bool NeighLeads(const AHorseRunner& Horse, const AHorseRunner& Other)
{
    return Horse.GetPlayerState()->GetPlayerId() < Other.GetPlayerState()->GetPlayerId();
}

// N through the rider's own player input, as the keyboard sends it.
void NeighKey(AHorseRunner& Horse, EInputEvent Event)
{
    if (auto* PC = Cast<APlayerController>(Horse.GetController()))
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::N, Event, Event == IE_Pressed ? 1.f : 0.f));
}

bool NeighIsLate()
{
    return FParse::Param(FCommandLine::Get(), TEXT("NeighLate"));
}

// The component-space rest transform of a bone.
FTransform NeighRest(const FReferenceSkeleton& Skeleton, int32 Bone)
{
    FTransform Rest = FTransform::Identity;
    for (; Bone != INDEX_NONE; Bone = Skeleton.GetParentIndex(Bone))
        Rest = Rest * Skeleton.GetRefBonePose()[Bone];
    return Rest;
}

// How far the posed head is turned from its rest rotation relative to the poll.
float NeighHeadTurn(UNaqeebMesh& Mesh)
{
    const USkeletalMesh* Model = Mesh.GetSkeletalMeshAsset();
    if (!Model)
        return 0;
    const FReferenceSkeleton& Skeleton = Model->GetRefSkeleton();
    const int32 Head = Skeleton.FindBoneIndex(TEXT("Head"));
    const TArray<FTransform>& Posed = Mesh.GetBoneSpaceTransforms();
    if (!Posed.IsValidIndex(Head))
        return 0;
    return float(FMath::RadiansToDegrees(Posed[Head].GetRotation().AngularDistance(Skeleton.GetRefBonePose()[Head].GetRotation())));
}

// Degrees between where the posed left ear opens, seen from above, and the direction to a caller.
float NeighEarOff(UNaqeebMesh& Mesh, const AActor& Caller)
{
    const USkeletalMesh* Model = Mesh.GetSkeletalMeshAsset();
    if (!Model)
        return 180;
    const FReferenceSkeleton& Skeleton = Model->GetRefSkeleton();
    const int32 Ear = Skeleton.FindBoneIndex(TEXT("Ear_L"));
    if (Ear == INDEX_NONE)
        return 180;
    const FQuat Component = Mesh.GetComponentQuat();
    const FQuat Posed = Mesh.GetBoneQuaternion(Skeleton.GetBoneName(Ear), EBoneSpaces::WorldSpace);
    const FQuat Rest = Component * NeighRest(Skeleton, Ear).GetRotation();
    // At rest the ear opens forward, which is -X for the model.
    const FVector Open = (Posed * Rest.Inverse()).RotateVector(Component.RotateVector(-FVector::ForwardVector)).GetSafeNormal2D();
    const FVector To = (Caller.GetActorLocation() - Mesh.GetOwner()->GetActorLocation()).GetSafeNormal2D();
    return float(FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(Open, To), -1., 1.))));
}

FString NeighDescribe(const TArray<FNeighSighting>& Seen)
{
    FString Text;
    for (const FNeighSighting& S : Seen)
        Text += FString::Printf(TEXT(" [call %u kind %u strength %.2f pitch %.2f drawn %.2f puffs %d ring %.0f head %.0f ear %.0f%s]"), S.Serial,
                                S.Kind, S.Strength, S.Pitch, S.Drawn, S.Puffs, S.Ring, S.Head, S.EarOff, S.bCut ? TEXT(" cut") : TEXT(""));
    return Text;
}
} // namespace

void UNeighProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    if (NeighIsLate())
        return;
    auto* Neigh = Self.FindComponentByClass<UNeighCall>();
    AHorseRunner* OtherHorse = NeighOtherHorse(Self);
    auto* Other = OtherHorse ? OtherHorse->FindComponentByClass<UNeighCall>() : nullptr;
    if (!Neigh || !Other || !Self.GetPlayerState() || !OtherHorse->GetPlayerState())
    {
        if (Elapsed > 5)
            Fail(TEXT("a horse has no NeighCall component or player"));
        return;
    }
    Clock += DeltaTime;
    if (!Neigh->LastRefusal.IsEmpty())
    {
        Refusals.AddUnique(Neigh->LastRefusal);
        Neigh->LastRefusal.Empty();
    }
    if (!Neigh->ServerRefusal.IsEmpty())
    {
        ServerRefusals.AddUnique(Neigh->ServerRefusal);
        Neigh->ServerRefusal.Empty();
    }
    if (Step < 0)
        return Encore(*Neigh);
    if (NeighLeads(Self, *OtherHorse))
        Lead(Self, *Neigh, *Other);
    else
        Follow(Self, *Neigh, *Other);
    if (Step >= 0 && Clock > 40)
        Fail(FString::Printf(TEXT("incomplete at step %d"), Step));
}

void UNeighProbe::Lead(AHorseRunner& Self, UNeighCall& Neigh, UNeighCall& Other)
{
    auto At = [&](float Delay) {
        if (Clock < Mark + Delay)
            return false;
        Mark = Clock;
        ++Step;
        return true;
    };
    switch (Step)
    {
    case 0: // A tap on the N key.
        if (At(1))
            NeighKey(Self, IE_Pressed);
        break;
    case 1:
        if (At(.1f))
            NeighKey(Self, IE_Released);
        break;
    case 2: // A full breath on the N key, which the follower cuts short.
        if (At(1.9f))
            NeighKey(Self, IE_Pressed);
        break;
    case 3:
        if (At(1.4f))
            NeighKey(Self, IE_Released);
        break;
    case 4:
        if (Neigh.LatestCall().Serial == 2 && Neigh.LatestCall().CutAt >= 0 && Neigh.Shown().CutAt >= 0 &&
            Other.LatestCall().Kind == uint8(neigh::Kind::Interrupt))
        {
            bCut = true;
            Mark = Clock;
            ++Step;
        }
        else if (Clock > Mark + 4)
            Fail(TEXT("the follower never cut the held call short"));
        break;
    case 5: // Another full breath, which the follower joins.
        if (At(1.5f))
            Neigh.Press();
        break;
    case 6:
        if (At(1.4f))
            Neigh.Release();
        break;
    case 7:
        if (Other.LatestCall().Kind == uint8(neigh::Kind::Harmony) && Other.LatestCall().Partner.Get() == &Self)
        {
            bHarmony = true;
            Mark = Clock;
            ++Step;
        }
        else if (Clock > Mark + 4)
            Fail(TEXT("the follower never joined in harmony"));
        break;
    case 8: // Spam taps once the follower has let its breath go.
        if (At(4.5f))
            Neigh.Press();
        break;
    case 9:
        if (At(.1f))
            Neigh.Release();
        break;
    case 10: // Still calling: refused here and by the server.
        if (At(.1f))
        {
            Neigh.Press();
            Neigh.ServerDraw(0);
        }
        break;
    case 11:
        if (At(.5f))
            Neigh.Press();
        break;
    case 12:
        if (At(.1f))
            Neigh.Release();
        break;
    case 13:
        if (At(.6f))
            Neigh.Press();
        break;
    case 14:
        if (At(.1f))
            Neigh.Release();
        break;
    case 15: // Out of breath: refused here and by the server.
        if (At(.65f))
        {
            Neigh.Press();
            Neigh.ServerDraw(0);
        }
        break;
    case 16:
        if (Clock < Mark + 1.5f)
            break;
        if (Neigh.LatestCall().Serial == 6 && !Neigh.IsHolding() && bCut && bHarmony && Refusals.Contains(TEXT("still calling")) &&
            Refusals.Contains(TEXT("out of breath")) && ServerRefusals.Contains(TEXT("still calling")) &&
            ServerRefusals.Contains(TEXT("out of breath")))
            Pass(TEXT("tapped, was cut short, was joined in harmony and was refused for still calling and for being out of breath"));
        else
            Fail(FString::Printf(TEXT("%u calls, cut %d, harmony %d, refused here [%s], by the server [%s]"), Neigh.LatestCall().Serial, bCut,
                                 bHarmony, *FString::Join(Refusals, TEXT(", ")), *FString::Join(ServerRefusals, TEXT(", "))));
        Step = -1;
        NextEncore = Clock + 2.5f;
        break;
    default:
        break;
    }
}

void UNeighProbe::Follow(AHorseRunner& Self, UNeighCall& Neigh, UNeighCall& Other)
{
    const FNeighRelease& Leader = Other.LatestCall();
    const double Into = Neigh.ServerNow() - Leader.At;
    switch (Step)
    {
    case 0: // Cut the lead's full breath short with a tap.
        if (Leader.Serial == 2 && Leader.Strength > .5f && Into > .25 && Into < Leader.Length - .5)
        {
            Neigh.Press();
            Mark = Clock;
            ++Step;
        }
        break;
    case 1:
        if (Clock >= Mark + .08f)
        {
            Neigh.Release();
            Mark = Clock;
            ++Step;
        }
        break;
    case 2:
        if (Neigh.LatestCall().Serial == 1)
        {
            if (Neigh.LatestCall().Kind != uint8(neigh::Kind::Interrupt) || Neigh.LatestCall().Partner != Other.GetOwner())
                return Fail(FString::Printf(TEXT("the tap during the lead's call was not a cut but kind %u"), Neigh.LatestCall().Kind));
            ++Step;
        }
        else if (Clock > Mark + 3)
            Fail(TEXT("the server never answered the tap"));
        break;
    case 3: // Join the lead's next full breath.
        if (Leader.Serial == 3 && Leader.Strength > .5f && Into >= 0 && Into < .4)
        {
            Neigh.Press();
            Mark = Clock;
            ++Step;
        }
        break;
    case 4:
        if (Clock >= Mark + .5f)
        {
            Neigh.Release();
            Mark = Clock;
            ++Step;
        }
        break;
    case 5:
        if (Neigh.LatestCall().Serial == 2)
        {
            const FNeighRelease& Mine = Neigh.LatestCall();
            if (Mine.Kind != uint8(neigh::Kind::Harmony) || FMath::Abs(Mine.Pitch - neigh::fifthFrom(Leader.Pitch)) > .01f)
                return Fail(FString::Printf(TEXT("the held release was kind %u at pitch %.3f against the lead's %.3f"), Mine.Kind, Mine.Pitch, Leader.Pitch));
            bHarmony = true;
            Mark = Clock;
            ++Step;
        }
        else if (Clock > Mark + 3)
            Fail(TEXT("the server never answered the held release"));
        break;
    case 6: // Draw a breath, then open a menu, which shows the cursor. It must never call.
        if (Clock >= Mark + 2.5f)
        {
            Neigh.Press();
            Mark = Clock;
            ++Step;
        }
        break;
    case 7:
        if (Clock >= Mark + .9f)
        {
            if (auto* PC = Cast<APlayerController>(Self.GetController()))
                PC->SetShowMouseCursor(true);
            Mark = Clock;
            ++Step;
        }
        break;
    case 8:
    {
        if (Clock < Mark + 1.5f)
            break;
        if (auto* PC = Cast<APlayerController>(Self.GetController()))
            PC->SetShowMouseCursor(false);
        if (Neigh.LatestCall().Serial == 2 && !Neigh.IsHolding() && Neigh.LastLetGo == TEXT("a menu opened") && bHarmony)
            Pass(TEXT("cut in on the lead, joined it in harmony and let a breath go without calling when a menu opened"));
        else
            Fail(FString::Printf(TEXT("%u calls, holding %d, harmony %d, let go '%s'"), Neigh.LatestCall().Serial, Neigh.IsHolding(), bHarmony,
                                 *Neigh.LastLetGo));
        Step = -2; // followers never encore
        break;
    }
    default:
        break;
    }
}

void UNeighProbe::Encore(UNeighCall& Neigh)
{
    // Keeps calling for Tools/Neigh/test-session.sh, so a late joiner arrives mid-conversation.
    if (Step != -1 || !FParse::Param(FCommandLine::Get(), TEXT("NeighEncore")))
        return;
    if (bEncoreHeld && Clock >= NextEncore + .1f)
    {
        Neigh.Release();
        bEncoreHeld = false;
        NextEncore = Clock + 2.5f;
    }
    else if (!bEncoreHeld && Clock >= NextEncore)
    {
        Neigh.Press();
        bEncoreHeld = Neigh.IsHolding();
        if (!bEncoreHeld)
            NextEncore = Clock + 1;
    }
}

void UNeighProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    // The conversation is between the first two riders. A late joiner only listens.
    const auto* State = GetWorld()->GetGameState();
    if (NeighIsLate() || !State || State->PlayerArray.Num() > 2)
        return;
    auto* Neigh = Peer.FindComponentByClass<UNeighCall>();
    AHorseRunner* Me = NeighOtherHorse(Peer);
    auto* Mine = Me ? Me->FindComponentByClass<UNeighCall>() : nullptr;
    auto* PeerMesh = Peer.FindComponentByClass<UNaqeebMesh>();
    auto* MyMesh = Me ? Me->FindComponentByClass<UNaqeebMesh>() : nullptr;
    if (!Neigh || !Mine || !PeerMesh || !MyMesh || !Peer.GetPlayerState() || !Me->GetPlayerState())
    {
        if (Elapsed > 5)
            Fail(TEXT("a horse has no NeighCall component, Naqeeb mesh or player"));
        return;
    }
    // Headless clients normally skip bone refresh when nothing is rendered.
    PeerMesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    MyMesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    const bool bLead = NeighLeads(Peer, *Me);

    // Breath drawn before the next release, then every call this client voiced.
    Drawn = FMath::Max(Drawn, Neigh->DrawAmount());
    if (Neigh->Voiced > Voiced)
    {
        Voiced = Neigh->Voiced;
        FNeighSighting Sighting;
        Sighting.Serial = Neigh->Shown().Serial;
        Sighting.Kind = Neigh->Shown().Kind;
        Sighting.Strength = Neigh->Shown().Strength;
        Sighting.Pitch = Neigh->Shown().Pitch;
        Sighting.Drawn = Drawn;
        Drawn = 0;
        Seen.Add(Sighting);
        LastCallAt = Elapsed;
    }
    if (!Seen.IsEmpty())
    {
        FNeighSighting& Last = Seen.Last();
        if (Elapsed - LastCallAt < 1)
        {
            Last.Puffs = FMath::Max(Last.Puffs, Neigh->GetBreath().live());
            Last.Ring = FMath::Max(Last.Ring, float(Neigh->GetBreath().ring()));
            Last.Head = FMath::Max(Last.Head, NeighHeadTurn(*PeerMesh));
            Last.EarOff = FMath::Min(Last.EarOff, NeighEarOff(*MyMesh, Peer));
        }
        Last.bCut |= Neigh->Shown().Serial == Last.Serial && Neigh->Shown().CutAt >= 0;
    }

    float BestEar = 180;
    for (const FNeighSighting& S : Seen)
        BestEar = FMath::Min(BestEar, S.EarOff);
    if (bLead)
    {
        if (Seen.Num() < 6 || Elapsed - LastCallAt < 1.5f)
        {
            if (Elapsed > 45)
                Fail(FString::Printf(TEXT("incomplete: lead calls%s"), *NeighDescribe(Seen)));
            return;
        }
        bool bGood = Seen.Num() == 6 && BestEar < 25;
        for (const FNeighSighting& S : Seen)
            bGood &= S.Kind == uint8(neigh::Kind::Solo) && S.Puffs >= 1 && S.Ring > 0 && S.Head > 4;
        const FNeighSighting& Tap = Seen[0];
        const FNeighSighting& Held = Seen[1];
        bGood = bGood && Tap.Strength == 0 && Tap.Drawn == 0 && Held.Strength > .9f && Held.Drawn > .6f && Held.bCut &&
                Held.Ring > 1.5f * Tap.Ring && Held.Puffs > Tap.Puffs && Held.Head > Tap.Head && Seen[2].Strength > .9f && Seen[2].Drawn > .6f;
        for (int32 I = 3; I < Seen.Num(); ++I)
            bGood &= Seen[I].Strength == 0 && Seen[I].Drawn == 0;
        if (bGood)
            Pass(TEXT("saw each of the lead's taps and held calls released without sound, the first held call cut short, and turned its ears to them"));
        else
            Fail(FString::Printf(TEXT("lead calls%s"), *NeighDescribe(Seen)));
        return;
    }

    // The follower draws a breath after its harmony and lets it go without calling.
    if (Seen.Num() >= 2)
    {
        // The harmony's own breath can still show for a frame after its release.
        if (Neigh->DrawAmount() > .3f && LetGoDrawn <= .3f)
        {
            LetGoSerial = Neigh->LatestCall().Serial;
            LetGoAt = Elapsed;
        }
        LetGoDrawn = FMath::Max(LetGoDrawn, Neigh->DrawAmount());
        if (LetGoDrawn > .3f && Neigh->DrawingSince() < 0 && !bLetGoSeen)
        {
            // The follower lets go about 0.4 s after the breath shows. The server's own stale
            // drop, 3.5 s after the press, must not count.
            if (Elapsed > LetGoAt + 1.2f)
                return Fail(FString::Printf(TEXT("the follower's breath lasted %.2f s after it showed; the let-go never reached the server"),
                                            Elapsed - LetGoAt));
            bLetGoSeen = true;
            LastCallAt = Elapsed; // wait a while for a call that must not come
        }
    }
    if (!bLetGoSeen || Elapsed - LastCallAt < 1.5f)
    {
        if (Elapsed > 45)
            Fail(FString::Printf(TEXT("incomplete: follower calls%s, breath let go %d"), *NeighDescribe(Seen), bLetGoSeen));
        return;
    }
    const float Fifth = float(neigh::fifthFrom(neigh::voicePitch(Mine->GetVoice())));
    const bool bGood = Seen.Num() == 2 && Seen[0].Kind == uint8(neigh::Kind::Interrupt) && Seen[0].Strength == 0 &&
                       Seen[1].Kind == uint8(neigh::Kind::Harmony) && Seen[1].Strength > .2f && Seen[1].Drawn > .1f &&
                       FMath::Abs(Seen[1].Pitch - Fifth) < .01f && Seen[0].Puffs >= 1 && Seen[1].Puffs > Seen[0].Puffs &&
                       BestEar < 25 && Neigh->LatestCall().Serial == LetGoSerial && Neigh->Voiced == 2;
    if (bGood)
        Pass(TEXT("saw the follower cut in, join in harmony a fifth away and let a drawn breath go without a call"));
    else
        Fail(FString::Printf(TEXT("follower calls%s, fifth %.3f, let go after call %u, now %u"), *NeighDescribe(Seen), Fifth, LetGoSerial,
                             Neigh->LatestCall().Serial));
}
