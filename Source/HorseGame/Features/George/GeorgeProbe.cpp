#include "Features/George/GeorgeProbe.h"

#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/George/George.h"
#include "Features/PaddockField/PaddockField.h"
#include "Features/PaddockMouth/PaddockControls.h"
#include "Features/PaddockMouth/PaddockMouth.h"
#include "Features/PaddockMouth/PaddockRules.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Misc/CommandLine.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"

namespace
{
constexpr float GeorgeProbeDeadline = 55; // seconds after both riders joined, before Tools/test-server.sh gives up
constexpr double GeorgeProbeAgreeCm = 30;  // how far a carried prop may differ between a client and the server
constexpr double GeorgeProbeHoldSeconds = 7;

FVector GeorgeProbeVec(george::Vec V) { return FVector(V.x, V.y, V.z); }
george::Vec GeorgeProbeVec(const FVector& V) { return {V.X, V.Y, 0}; }

const AHorseRunner* GeorgeProbeOtherHorse(const UWorld* World, const AHorseRunner& Horse)
{
    for (TActorIterator<AHorseRunner> It(const_cast<UWorld*>(World)); It; ++It)
    {
        if (*It != &Horse)
        {
            return *It;
        }
    }
    return nullptr;
}

// Settled once, while both horses still stand at their starts.
bool GeorgeProbeBitesFirst(const AHorseRunner& Horse, const AHorseRunner& Other)
{
    return Horse.GetActorLocation().Y > Other.GetActorLocation().Y;
}

// Distance from a point to one of the yard's solid rectangles.
double GeorgeProbeGap(const george::Vec& P, const george::Block& B)
{
    const double Turn = B.yaw * UE_DOUBLE_PI / 180;
    const double Dx = P.x - B.at.x, Dy = P.y - B.at.y;
    const double Lx = Dx * FMath::Cos(Turn) + Dy * FMath::Sin(Turn), Ly = -Dx * FMath::Sin(Turn) + Dy * FMath::Cos(Turn);
    return FMath::Sqrt(FMath::Square(FMath::Max(FMath::Abs(Lx) - B.hx, 0.)) + FMath::Square(FMath::Max(FMath::Abs(Ly) - B.hy, 0.)));
}

bool GeorgeProbeClear(const george::Vec& P, double Margin)
{
    for (const george::Block& Block : george::blocks())
    {
        if (GeorgeProbeGap(P, Block) < Margin)
        {
            return false;
        }
    }
    return true;
}

const TCHAR* GeorgeProbeProp(int32 Prop)
{
    static const TCHAR* const Names[] = {TEXT("apple 1"), TEXT("apple 2"), TEXT("apple 3"), TEXT("bucket"), TEXT("toolbox")};
    return Prop >= 0 && Prop < george::kProps ? Names[Prop] : TEXT("nothing");
}
} // namespace

// ---------------------------------------------------------------------------------------------
// Shared

void UGeorgeProbeBase::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UGeorgeProbeBase, Agreed);
}

bool UGeorgeProbeBase::SeesYard(FString& Why, bool& bExcess) const
{
    int32 Georges = 0, Props = 0, Missing = 0;
    for (TActorIterator<AGeorge> It(GetWorld()); It; ++It)
    {
        ++Georges;
    }
    for (TActorIterator<AGeorgeProp> It(GetWorld()); It; ++It)
    {
        ++Props;
    }
    for (int32 I = 0; I < george::kProps; ++I)
    {
        Missing += AGeorge::FindProp(GetWorld(), I) ? 0 : 1;
    }
    bExcess = Georges > 1 || Props > george::kProps;
    Why = FString::Printf(TEXT("this client sees %d George and %d props of the 5 (%d of them not told apart yet)"), Georges, Props, Missing);
    return Georges == 1 && Props == george::kProps && Missing == 0;
}

void UGeorgeProbeBase::Offer(uint8 Check)
{
    if (Agrees(Check) || Elapsed - OfferedAt < .25f)
    {
        return;
    }
    const AGeorge* George = AGeorge::Find(GetWorld());
    if (!George)
    {
        return;
    }
    OfferedAt = Elapsed;
    const george::State State = George->GetState();
    FVector Seen = FVector::ZeroVector;
    if (State.carrying != george::kNothing)
    {
        if (const AGeorgeProp* Prop = AGeorge::FindProp(GetWorld(), State.carrying))
        {
            Seen = Prop->GetActorLocation();
        }
    }
    ServerCompare(Check, uint8(State.chore), uint8(State.act), State.since, State.carrying, Seen);
}

void UGeorgeProbeBase::Stand(AHorseRunner& Self, const FVector& At, double Yaw)
{
    ServerPlace(At, float(Yaw));
    if (auto* PC = Cast<APlayerController>(Self.GetController()))
    {
        PC->SetControlRotation(FRotator(0, Yaw, 0));
    }
}

bool UGeorgeProbeBase::Standing(const AHorseRunner& Self, const FVector& At, double Yaw)
{
    return FVector::Dist2D(Self.GetActorLocation(), At) < 60 && FMath::Abs(FRotator::NormalizeAxis(Self.GetActorRotation().Yaw - Yaw)) < 25;
}

void UGeorgeProbeBase::ServerCompare_Implementation(uint8 Check, uint8 Chore, uint8 Act, double Since, uint8 Carrying, FVector Seen)
{
    const AGeorge* George = AGeorge::Find(GetWorld());
    if (!George || Check > 15 || (Check == 1 && Carrying == george::kNothing))
    {
        return;
    }
    // The news can be a frame old on either side, so the client keeps offering until they agree.
    const george::State Here = George->GetState();
    if (uint8(Here.chore) != Chore || uint8(Here.act) != Act || FMath::Abs(Here.since - Since) > 1e-3 || Here.carrying != Carrying)
    {
        return;
    }
    if (Carrying != george::kNothing)
    {
        const AGeorgeProp* Prop = AGeorge::FindProp(GetWorld(), Carrying);
        if (!Prop || !Prop->IsCarried() || Prop->GripCount() != 0 || FVector::Dist(Prop->GetActorLocation(), Seen) > GeorgeProbeAgreeCm)
        {
            UE_LOG(LogTemp, Warning, TEXT("George probe %d: the server's %s is %s, grips %d, %.0f cm from the client's"), int32(Check),
                   GeorgeProbeProp(Carrying), Prop && Prop->IsCarried() ? TEXT("carried") : TEXT("not carried"), Prop ? Prop->GripCount() : -1,
                   Prop ? FVector::Dist(Prop->GetActorLocation(), Seen) : -1.);
            return;
        }
    }
    Agreed |= uint16(1u << Check);
    GetOwner()->ForceNetUpdate();
}

void UGeorgeProbeBase::ServerSample_Implementation(uint8 Check, uint8 Which)
{
    const auto* Horse = Cast<AHorseRunner>(GetOwner());
    const auto* Mouth = Horse ? Horse->FindComponentByClass<UPaddockMouth>() : nullptr;
    const AGeorge* George = AGeorge::Find(GetWorld());
    const AGeorgeProp* Prop = AGeorge::FindProp(GetWorld(), Which);
    if (!Horse || !Mouth || !George || !Prop || Check > 15)
    {
        return;
    }
    const bool bHeld = Mouth->Held() == Prop && Prop->Holder(0) == Horse;
    const bool bHis = Prop->IsCarried() || George->GetState().carrying == Which;
    // 2: the horse holds an apple and George does not. 3: the horse holds nothing of his.
    const bool bOk = Check == 2 ? bHeld && !bHis : Check == 3 ? !bHeld && !Prop->Holder(0) && Prop->IsCarried() : false;
    if (bOk)
    {
        Agreed |= uint16(1u << Check);
        GetOwner()->ForceNetUpdate();
        return;
    }
    UE_LOG(LogTemp, Warning, TEXT("George probe %d: %s held by this horse %d, by anyone %d, in his hands %d"), int32(Check), GeorgeProbeProp(Which),
           int32(bHeld), int32(Prop->Holder(0) != nullptr), int32(bHis));
}

void UGeorgeProbeBase::ServerPlace_Implementation(FVector At, float Yaw)
{
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    if (!Horse)
    {
        return;
    }
    const double Z = UPaddockFieldFeature::GroundZ(*GetWorld(), At.X, At.Y) + Horse->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 4;
    Horse->GetCharacterMovement()->StopMovementImmediately();
    Horse->SetActorLocationAndRotation(FVector(At.X, At.Y, Z), FRotator(0, Yaw, 0), false, nullptr, ETeleportType::TeleportPhysics);
    Horse->ForceNetUpdate();
}

// ---------------------------------------------------------------------------------------------
// Two riders

void UGeorgeProbe::Next()
{
    ++Step;
    StepAt = Elapsed;
    SettledAt = -1;
}

void UGeorgeProbe::Tap(AHorseRunner& Self, bool bRelease)
{
    auto* PC = Cast<APlayerController>(Self.GetController());
    if (!PC)
    {
        return;
    }
    using PaddockControls::EAction;
    Pressed = PaddockControls::Current().Get(bRelease ? EAction::Release : EAction::Bite);
    PC->InputKey(FInputKeyEventArgs::CreateSimulated(Pressed, IE_Pressed, 1));
    PressedAt = Elapsed;
}

void UGeorgeProbe::Reach(AHorseRunner& Self, const FVector& Point, double Behind, double FirstYaw)
{
    // The first way round that leaves the horse clear of the crate, tree, trough and hut.
    double Best = FirstYaw;
    for (const double Turn : {0., 180., 90., -90.})
    {
        const double Yaw = FirstYaw + Turn;
        const FVector Dir = FRotator(0, Yaw, 0).Vector();
        if (GeorgeProbeClear(GeorgeProbeVec(Point - Dir * Behind), 130))
        {
            Best = Yaw;
            break;
        }
    }
    Goal = Point - FRotator(0, Best, 0).Vector() * Behind;
    GoalYaw = Best;
    Stand(Self, Goal, GoalYaw);
}

bool UGeorgeProbe::Observe(const AGeorge& George)
{
    const george::State State = George.GetState();
    switch (Seeing)
    {
    case 0: // the same news as the server
        Offer(0);
        if (Agrees(0))
        {
            ++Seeing;
        }
        else if (Elapsed > 20)
        {
            Fail(FString::Printf(TEXT("the server never agreed with this client on chore %d, act %d, since %.2f, carrying %s"), int32(State.chore),
                                 int32(State.act), State.since, GeorgeProbeProp(State.carrying)));
        }
        break;
    case 1: // whatever he carries rides in his hands, offers no grip and is in the same place everywhere
    {
        if (State.carrying == george::kNothing)
        {
            CarriedAt = 0;
            break;
        }
        const AGeorgeProp* Prop = AGeorge::FindProp(GetWorld(), State.carrying);
        if (!CarriedAt)
        {
            CarriedAt = Elapsed;
        }
        if (!Prop || !Prop->IsCarried() || Prop->GripCount() != 0)
        {
            // The news may come a frame before the prop is drawn in his hands.
            if (Elapsed - CarriedAt > 1.5f)
            {
                Fail(FString::Printf(TEXT("he carries the %s but it is %s and offers %d grips"), GeorgeProbeProp(State.carrying),
                                     Prop && Prop->IsCarried() ? TEXT("in his hands") : TEXT("not in his hands"), Prop ? Prop->GripCount() : -1));
            }
            break;
        }
        Offer(1);
        if (Agrees(1))
        {
            ++Seeing;
            CarriedAt = 0;
        }
        else if (Elapsed - CarriedAt > 8)
        {
            Fail(FString::Printf(TEXT("the server never agreed on the %s in his hands, within %.0f cm"), GeorgeProbeProp(State.carrying),
                                 GeorgeProbeAgreeCm));
        }
        break;
    }
    case 2: // an apple he carries ends up in the crate
    {
        if (Apple < 0)
        {
            Apple = george::isApple(State.carrying) ? State.carrying : -1;
            break;
        }
        const AGeorgeProp* Prop = AGeorge::FindProp(GetWorld(), Apple);
        if (!Prop || Prop->Holder(0))
        {
            Apple = -1; // a horse got it instead
        }
        else if (!Prop->IsCarried() && State.carrying != Apple &&
                 FVector::Dist2D(Prop->GetActorLocation(), GeorgeProbeVec(george::crated(Apple))) < 35)
        {
            ++Seeing;
        }
        break;
    }
    default:
        break;
    }
    return Seeing == 3;
}

bool UGeorgeProbe::Bites(AHorseRunner& Self, const AGeorge& George, UPaddockMouth& Mouth)
{
    const george::State State = George.GetState();
    const double Now = AGeorge::ServerNow(*GetWorld());
    const float Waited = Elapsed - StepAt;
    const AGeorgeProp* Prop = Which >= 0 ? AGeorge::FindProp(GetWorld(), Which) : nullptr;
    if (Tries > 14)
    {
        Fail(FString::Printf(TEXT("gave up at step %d after %d tries"), Step, Tries));
        return false;
    }
    switch (Step)
    {
    case 0: // an apple on the ground, and the nose over it
    {
        int32 Pick = -1;
        for (int32 I = george::Apple1; I <= george::Apple3; ++I)
        {
            const AGeorgeProp* Fruit = AGeorge::FindProp(GetWorld(), I);
            if (!Fruit || Fruit->IsCarried() || Fruit->Holder(0) || State.carrying == I ||
                FVector::Dist2D(Fruit->GetActorLocation(), GeorgeProbeVec(george::crated(I))) < 60)
            {
                continue;
            }
            if (Pick < 0 || State.target == I) // the one he wants, if there is one
            {
                Pick = I;
            }
        }
        if (Pick < 0)
        {
            if (Waited > 12)
            {
                Fail(TEXT("no apple was left on the ground to bite"));
            }
            return false;
        }
        Which = Pick;
        Reach(Self, AGeorge::FindProp(GetWorld(), Which)->GetActorLocation(), 175, 0);
        Next();
        break;
    }
    case 1: // wait until the server has put the rider there, then bite
        if (!Prop || Prop->IsCarried() || Prop->Holder(0))
        {
            ++Tries;
            Step = 0;
            StepAt = Elapsed;
        }
        else if (!Standing(Self, Goal, GoalYaw))
        {
            SettledAt = -1;
            if (Waited > 1.5f)
            {
                ++Tries;
                Stand(Self, Goal, GoalYaw);
                StepAt = Elapsed;
            }
        }
        else if (SettledAt < 0)
        {
            SettledAt = Elapsed;
        }
        else if (Elapsed - SettledAt > .3f)
        {
            Tap(Self, false);
            Next();
        }
        break;
    case 2: // the grip arrives
        if (const auto* Held = Cast<AGeorgeProp>(Mouth.Held()))
        {
            if (!george::isApple(Held->Which()))
            {
                return Fail(FString::Printf(TEXT("the bite took the %s"), GeorgeProbeProp(Held->Which()))), false;
            }
            Which = Held->Which();
            LastAt = Held->GetActorLocation();
            bWaited = false;
            Next();
        }
        else if (Mouth.Held())
        {
            return Fail(TEXT("the bite took something that is not one of George's props")), false;
        }
        else if (Waited > 1.2f)
        {
            ++Tries;
            Step = 0;
            StepAt = Elapsed;
        }
        break;
    case 3: // hold it while he wants it
    {
        if (!Prop || Mouth.Held() != Prop)
        {
            return Fail(FString::Printf(TEXT("the horse lost the %s after %.1f s (George carrying %s, act %d)"), GeorgeProbeProp(Which), Waited,
                                        GeorgeProbeProp(State.carrying), int32(State.act))),
                   false;
        }
        if (Prop->IsCarried() || State.carrying == Which)
        {
            return Fail(FString::Printf(TEXT("George took the %s out of the horse's mouth after %.1f s"), GeorgeProbeProp(Which), Waited)), false;
        }
        const FVector At = Prop->GetActorLocation();
        // The first second lets the grip spring pull it up to the nose.
        if (Waited > 1.5f)
        {
            const FVector Nose = Paddock::Mouth(Self.GetActorLocation(), Self.GetActorForwardVector());
            if (FVector::Dist(At, LastAt) > 40 || FVector::Dist(At, Nose) > 180)
            {
                return Fail(FString::Printf(TEXT("the %s jumped %.0f cm in a frame and sits %.0f cm from the nose (%.1f s in, frame %.0f ms, %s to %s, "
                                                 "horse at %s)"),
                                            GeorgeProbeProp(Which), FVector::Dist(At, LastAt), FVector::Dist(At, Nose), Waited,
                                            GetWorld()->GetDeltaSeconds() * 1000, *LastAt.ToCompactString(), *At.ToCompactString(),
                                            *Self.GetActorLocation().ToCompactString())),
                       false;
            }
        }
        LastAt = At;
        bWaited |= State.target == Which && (State.act == george::Act::Wait || State.act == george::Act::GiveUp);
        if (Waited > GeorgeProbeHoldSeconds)
        {
            Sample(2, Which);
            Next();
        }
        break;
    }
    case 4: // the server agrees the horse holds it and George does not
        if (Agrees(2))
        {
            Tap(Self, true);
            Next();
        }
        else if (Waited > 2)
        {
            Fail(FString::Printf(TEXT("the server does not see this horse holding the %s alone"), GeorgeProbeProp(Which)));
        }
        break;
    case 5: // let go
        if (!Mouth.Held())
        {
            Next();
        }
        else if (Waited > 1)
        {
            ++Tries;
            Tap(Self, true);
            StepAt = Elapsed;
        }
        break;
    case 6: // a prop in his hands, with time left to reach it before he moves on
    {
        const bool bStands = State.act == george::Act::Look || State.act == george::Act::Wait;
        if (State.carrying == george::kNothing || (!bStands && State.act != george::Act::Walk))
        {
            if (Elapsed > GeorgeProbeDeadline - 8)
            {
                Fail(TEXT("he never carried anything for the second bite"));
            }
            break;
        }
        const AGeorgeProp* Carried = AGeorge::FindProp(GetWorld(), State.carrying);
        if (!Carried || george::duration(State) - george::age(State, Now) < (bStands ? 1.1 : 2.2))
        {
            break;
        }
        Which = State.carrying;
        Reach(Self, Carried->GetActorLocation(), 120, bStands ? george::facing(State, Now) : george::heading(State.from, State.to));
        Next();
        break;
    }
    case 7: // bite at it
        if (State.carrying != Which || Waited > 4)
        {
            ++Tries;
            Step = 6;
            StepAt = Elapsed;
        }
        else if (!Standing(Self, Goal, GoalYaw))
        {
            SettledAt = -1;
        }
        else if (SettledAt < 0)
        {
            SettledAt = Elapsed;
        }
        else if (Elapsed - SettledAt > .15f)
        {
            Tap(Self, false);
            Next();
        }
        break;
    case 8:
        if (Waited > .5f)
        {
            Sample(3, Which);
            Next();
        }
        break;
    case 9: // nothing came into the mouth
        if (Prop && Mouth.Held() == Prop)
        {
            return Fail(FString::Printf(TEXT("the horse got the %s out of George's hands"), GeorgeProbeProp(Which))), false;
        }
        if (Agrees(3))
        {
            return true;
        }
        if (Waited > 1.5f)
        {
            Fail(FString::Printf(TEXT("the server says the bite at the %s in his hands was not refused"), GeorgeProbeProp(Which)));
        }
        break;
    default:
        break;
    }
    return false;
}

bool UGeorgeProbe::Blocks(AHorseRunner& Self, const AGeorge& George)
{
    const george::State State = George.GetState();
    const double Now = AGeorge::ServerNow(*GetWorld());
    const george::Vec Here = george::place(State, Now);
    const float Waited = Elapsed - StepAt;
    if (!bHome)
    {
        bHome = true;
        Home = Self.GetActorLocation();
        HomeYaw = Self.GetActorRotation().Yaw;
    }
    switch (Step)
    {
    case 0: // a long walk, and a place on it ahead of him
    {
        if (State.act != george::Act::Walk || george::distance(Here, State.to) < 650)
        {
            break;
        }
        const george::Vec Ahead = Here + lowpoly::unit(State.to - State.from) * 300;
        if (!GeorgeProbeClear(Ahead, 130))
        {
            break;
        }
        Stand(Self, GeorgeProbeVec(Ahead), george::heading(State.from, State.to) + 180);
        PlacedAt = Now;
        Next();
        break;
    }
    case 1: // he stops for the horse
        if (State.act == george::Act::Wait && State.since >= PlacedAt - .1)
        {
            Rest = GeorgeProbeVec(Here);
            Next();
        }
        else if (Waited > 9)
        {
            Fail(FString::Printf(TEXT("he did not wait for the horse on his path: act %d, %.0f cm from it"), int32(State.act),
                                 FVector::Dist2D(Self.GetActorLocation(), GeorgeProbeVec(Here))));
        }
        break;
    case 2: // and stands still
        if (State.act != george::Act::Wait)
        {
            Fail(FString::Printf(TEXT("he stopped waiting after %.1f s with the horse still in his way (act %d)"), Waited, int32(State.act)));
        }
        else if (FVector::Dist2D(GeorgeProbeVec(Here), Rest) > 15)
        {
            Fail(FString::Printf(TEXT("he kept walking while he waited: %.0f cm"), FVector::Dist2D(GeorgeProbeVec(Here), Rest)));
        }
        else if (Waited > 2)
        {
            Stand(Self, Home, HomeYaw);
            PlacedAt = Now;
            Next();
        }
        break;
    case 3: // the way is clear and he walks on
        if (State.act == george::Act::Walk && State.since >= PlacedAt - .1)
        {
            Next();
        }
        else if (Waited > 7)
        {
            Fail(FString::Printf(TEXT("he did not walk on when the horse left: act %d"), int32(State.act)));
        }
        break;
    case 4:
        if (FVector::Dist2D(GeorgeProbeVec(Here), Rest) > 60)
        {
            return true;
        }
        if (Waited > 4)
        {
            Fail(TEXT("he began to walk but never left the spot where he waited"));
        }
        break;
    default:
        break;
    }
    return false;
}

void UGeorgeProbe::Drive(AHorseRunner& Self, float Delta)
{
    if (bDone)
    {
        return;
    }
    if (Pressed.IsValid() && Elapsed - PressedAt > .06f)
    {
        if (auto* PC = Cast<APlayerController>(Self.GetController()))
        {
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(Pressed, IE_Released, 0));
        }
        Pressed = FKey();
    }
    const AGeorge* George = AGeorge::Find(GetWorld());
    const AHorseRunner* Peer = GeorgeProbeOtherHorse(GetWorld(), Self);
    auto* Mouth = Self.FindComponentByClass<UPaddockMouth>();
    FString Why;
    bool bExcess = false;
    if (!George || !Peer || !Mouth || !SeesYard(Why, bExcess))
    {
        if (bExcess || Elapsed > 15)
        {
            Fail(George && Peer && Mouth ? Why : TEXT("the rider has no George, peer or mouth"));
        }
        return;
    }
    if (!Role)
    {
        Role = GeorgeProbeBitesFirst(Self, *Peer) ? 1 : 2;
    }
    if (Elapsed > GeorgeProbeDeadline)
    {
        return Fail(FString::Printf(TEXT("stalled as %s in step %d, seeing %d, apple %d, agreed %d"), Role == 1 ? TEXT("biter") : TEXT("blocker"),
                                    Step, Seeing, Apple, int32(Agrees(0)) | int32(Agrees(1)) << 1 | int32(Agrees(2)) << 2 | int32(Agrees(3)) << 3));
    }
    const bool bSeen = Observe(*George);
    const bool bMine = Role == 1 ? Bites(Self, *George, *Mouth) : Blocks(Self, *George);
    if (bSeen && bMine)
    {
        bDone = true;
        if (Role == 1)
        {
            Pass(FString::Printf(TEXT("same George as the server, %s in the crate, held an apple while he %s, a bite at his hands got nothing"),
                                 GeorgeProbeProp(Apple), bWaited ? TEXT("waited") : TEXT("worked on")));
        }
        else
        {
            Pass(TEXT("same George as the server, he waited for the horse in his way and walked on once it left"));
        }
    }
}

void UGeorgeProbe::Watch(AHorseRunner& Peer, float Delta)
{
    const AGeorge* George = AGeorge::Find(GetWorld());
    const AHorseRunner* Self = GeorgeProbeOtherHorse(GetWorld(), Peer);
    const auto* Mouth = Peer.FindComponentByClass<UPaddockMouth>();
    FString Why;
    bool bExcess = false;
    if (!George || !Self || !Mouth || !SeesYard(Why, bExcess))
    {
        if (bExcess || Elapsed > 15)
        {
            Fail(George && Self && Mouth ? Why : TEXT("the peer has no George, rider or mouth"));
        }
        return;
    }
    if (!PeerRole)
    {
        PeerRole = GeorgeProbeBitesFirst(Peer, *Self) ? 1 : 2;
    }
    if (Elapsed > GeorgeProbeDeadline)
    {
        return Fail(FString::Printf(TEXT("never saw the %s peer finish: watched %.1f s"), PeerRole == 1 ? TEXT("biting") : TEXT("blocking"),
                                    Watched));
    }
    const george::State State = George->GetState();
    if (PeerRole == 1)
    {
        const auto* Held = Cast<AGeorgeProp>(Mouth->Held());
        if (!Held || !george::isApple(Held->Which()))
        {
            Watched = 0;
            bLast = false;
            return;
        }
        const FVector At = Held->GetActorLocation();
        if (Held->IsCarried() || State.carrying == Held->Which())
        {
            return Fail(FString::Printf(TEXT("George carried the %s the peer was holding"), GeorgeProbeProp(Held->Which())));
        }
        // The first moment lets the spring lift it to the nose.
        if (Watched > 1.5f && bLast && FVector::Dist(At, Last) > 40)
        {
            return Fail(FString::Printf(TEXT("the peer's %s jumped %.0f cm in a frame"), GeorgeProbeProp(Held->Which()), FVector::Dist(At, Last)));
        }
        Last = At;
        bLast = true;
        Watched += Delta;
        if (Watched > 4)
        {
            Pass(FString::Printf(TEXT("saw the peer hold the %s for 4 s and George never carry it"), GeorgeProbeProp(Held->Which())));
        }
        return;
    }
    // The peer blocks him: he waits near the horse and does not move.
    const FVector Here = GeorgeProbeVec(george::place(State, AGeorge::ServerNow(*GetWorld())));
    if (State.act != george::Act::Wait || FVector::Dist2D(Peer.GetActorLocation(), Here) > 450)
    {
        Watched = 0;
        bLast = false;
        return;
    }
    if (!bLast)
    {
        Rest = Here;
        bLast = true;
    }
    if (FVector::Dist2D(Here, Rest) > 15)
    {
        return Fail(FString::Printf(TEXT("George moved %.0f cm while waiting for the peer"), FVector::Dist2D(Here, Rest)));
    }
    Watched += Delta;
    if (Watched > 1)
    {
        Pass(TEXT("saw George stand still and wait for the peer's horse"));
    }
}

void UGeorgeProbeFeature::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    FString Chore;
    if (!FParse::Value(FCommandLine::Get(), TEXT("GeorgeChore="), Chore))
    {
        FCommandLine::Append(TEXT(" -GeorgeChore=Apples"));
    }
}

// ---------------------------------------------------------------------------------------------
// The late joiner

void UGeorgeLateProbe::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    // The first rider drives alone, so skip the two-player gate of UPastureProbe.
    UActorComponent::TickComponent(Delta, Type, Tick);
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    if (GetNetMode() == NM_Client && Horse && Horse->IsLocallyControlled())
    {
        Drive(*Horse, Delta);
        Elapsed += Delta;
    }
}

void UGeorgeLateProbe::Drive(AHorseRunner& Self, float Delta)
{
    if (!bStarted)
    {
        bStarted = true;
        bJoiner = FParse::Param(FCommandLine::Get(), TEXT("GeorgeLateJoiner"));
    }
    const AGeorge* George = AGeorge::Find(GetWorld());
    if (!George)
    {
        if (bJoiner && Elapsed > 20)
        {
            Fail(TEXT("the late joiner never saw a George"));
        }
        return;
    }
    const george::State State = George->GetState();
    if (!bJoiner)
    {
        // Say when he is about to fetch a bucket or a toolbox, so the script knows when to join.
        const bool bFetch = State.chore == george::Chore::Feed || State.chore == george::Chore::Haul || State.chore == george::Chore::Tidy;
        const int32 Key = int32(State.chore) + george::kChores * State.day;
        if (bFetch && State.carrying == george::kNothing && Key != Cued &&
            (State.act == george::Act::Look || State.act == george::Act::Walk))
        {
            Cued = Key;
            UE_LOG(LogTemp, Display, TEXT("GeorgeLate cue chore %d day %d"), int32(State.chore), State.day);
        }
        return;
    }
    if (!SeenAt)
    {
        // What the server sent in the first bunch, before anything here could have drawn it.
        SeenAt = FMath::Max(Elapsed, .01f);
        bCarried = State.carrying != george::kNothing;
        Carried = State.carrying;
    }
    FString Why;
    bool bExcess = false;
    const bool bYard = SeesYard(Why, bExcess);
    if (bYard)
    {
        Offer(0);
    }
    if (bExcess || (!bYard && Elapsed - SeenAt > 3))
    {
        return Fail(Why);
    }
    if (bYard && Agrees(0))
    {
        const AGeorgeProp* Prop = bCarried ? AGeorge::FindProp(GetWorld(), Carried) : nullptr;
        if (Prop && Prop->GripCount() != 0 && Prop->IsCarried())
        {
            return Fail(TEXT("the carried prop offers a grip"));
        }
        Pass(FString::Printf(TEXT("late joiner saw one George and five props, the server's chore %d act %d and carrying %s, joined %s"),
                             int32(State.chore), int32(State.act), GeorgeProbeProp(State.carrying), bCarried ? TEXT("carrying") : TEXT("idle")));
    }
    else if (Elapsed - SeenAt > 4)
    {
        Fail(FString::Printf(TEXT("the late joiner and the server disagree on chore %d act %d carrying %s"), int32(State.chore),
                             int32(State.act), GeorgeProbeProp(State.carrying)));
    }
}
