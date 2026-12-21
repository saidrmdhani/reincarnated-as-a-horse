#include "Features/Neigh/Neigh.h"
#include "Features/Neigh/Voice.h"
#include "Features/PaddockExpression/PaddockExpression.h"
#include "Features/RideNaqeeb/RideNaqeeb.h"
#include "Foundation/LowPolyMesh.h"
#include "Async/Async.h"
#include "Components/AudioComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "ProceduralMeshComponent.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundWaveProcedural.h"

namespace
{
const FName NeighSlice(TEXT("Neigh"));

TAutoConsoleVariable<float> CVarNeighVolume(TEXT("neigh.Volume"), 1.f,
    TEXT("Volume of horse calls on this peer, 0 to 1. At 0 nothing is heard; the breath, the ring and the ears still show every call."));

const TCHAR* NeighKindName(uint8 Kind)
{
    switch (static_cast<neigh::Kind>(Kind))
    {
    case neigh::Kind::Interrupt:
        return TEXT("cut in");
    case neigh::Kind::Harmony:
        return TEXT("harmony");
    default:
        return TEXT("solo");
    }
}

FVector NeighToUnreal(const lowpoly::Vec& V)
{
    return FVector(V.x, V.y, V.z);
}

lowpoly::Vec NeighFromUnreal(const FVector& V)
{
    return {V.X, V.Y, V.Z};
}

// The breath's triangles as one section. Every frame has the same corners, so updates are cheap.
void NeighFill(const lowpoly::Shape& Shape, TArray<FVector>& Vertices, TArray<FVector>& Normals, TArray<FColor>& Colours)
{
    Vertices.SetNum(Shape.size(), EAllowShrinking::No);
    Normals.SetNum(Shape.size(), EAllowShrinking::No);
    Colours.SetNum(Shape.size(), EAllowShrinking::No);
    for (int32 I = 0; I < int32(Shape.size()); ++I)
    {
        const lowpoly::Corner& Corner = Shape[size_t(I)];
        Vertices[I] = NeighToUnreal(Corner.at);
        Normals[I] = NeighToUnreal(Corner.normal);
        Colours[I] = FColor(Corner.colour.r, Corner.colour.g, Corner.colour.b, 0); // alpha 0: nothing glows
    }
}
} // namespace

UNeighFeature::UNeighFeature()
{
    bEnabledByDefault = true;
}

void UNeighFeature::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    float Volume = 1;
    if (FParse::Value(FCommandLine::Get(), TEXT("NeighVolume="), Volume))
        CVarNeighVolume->Set(FMath::Clamp(Volume, 0.f, 1.f), ECVF_SetByCommandline);
}

void UNeighFeature::HorseReady(AHorseRunner& Horse)
{
    // Each horse gets its own voice in order of arrival, so friends can tell who called.
    if (auto* Call = AddReplicatedComponent<UNeighCall>(Horse))
        Call->Voice = NextVoice++;
}

UNeighCall::UNeighCall()
{
    PrimaryComponentTick.bCanEverTick = true;
}

float UNeighCall::Volume()
{
    return FMath::Clamp(CVarNeighVolume.GetValueOnGameThread(), 0.f, 1.f);
}

void UNeighCall::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UNeighCall, Call);
    // The rider predicts its own breath.
    DOREPLIFETIME_CONDITION(UNeighCall, DrawSince, COND_SkipOwner);
    DOREPLIFETIME(UNeighCall, Voice);
}

double UNeighCall::ServerNow() const
{
    const auto* State = GetWorld()->GetGameState();
    return State ? State->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds();
}

double UNeighCall::DrawingSince() const
{
    const auto* Horse = Cast<APawn>(GetOwner());
    return Horse && Horse->IsLocallyControlled() ? PressedAt : DrawSince;
}

float UNeighCall::DrawAmount() const
{
    const double Since = DrawingSince();
    if (Since < 0)
        return 0;
    // Nothing shows during a tap, so a tap and a held call look different from the start.
    return FMath::Clamp(float((ServerNow() - Since - neigh::kTapSeconds) / (neigh::kFullBreath - neigh::kTapSeconds)), 0.f, 1.f);
}

float UNeighCall::Listening() const
{
    const double Left = HeardUntil - GetWorld()->GetTimeSeconds();
    if (!Heard.IsValid() || Left <= 0)
        return 0;
    return float(FMath::Min(1., (HeardFor - Left) / .15) * FMath::Min(1., Left / .5));
}

void UNeighCall::BeginPlay()
{
    Super::BeginPlay();
    // A call that arrived with the horse happened before this peer was watching.
    if (VoicedSerial != Call.Serial)
    {
        UE_LOG(LogTemp, Display, TEXT("Neigh joined after call %u of %s: released before this peer arrived"), Call.Serial, *GetOwner()->GetName());
        VoicedSerial = Call.Serial;
    }
    if (GetNetMode() == NM_DedicatedServer)
        return;
    if (FSlateApplication::IsInitialized())
        Activation = FSlateApplication::Get().OnApplicationActivationStateChanged().AddWeakLambda(this, [this](bool bActive) {
            // Focus loss also releases every key. Let the breath go first, so it never calls.
            if (!bActive)
                LoseInput(TEXT("the window lost focus"));
        });

    // Client-only and never replicated: the breath of this horse as this peer sees it.
    Puffs = NewObject<UProceduralMeshComponent>(GetOwner(), TEXT("NeighBreath"));
    Puffs->SetUsingAbsoluteLocation(true);
    Puffs->SetUsingAbsoluteRotation(true);
    Puffs->SetUsingAbsoluteScale(true);
    Puffs->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Puffs->SetCanEverAffectNavigation(false);
    Puffs->SetCastShadow(false);
    Puffs->bAffectDistanceFieldLighting = false;
    Puffs->RegisterComponent();
    Puffs->SetWorldTransform(FTransform::Identity);
    TArray<int32> Triangles;
    for (int32 I = 0; I < neigh::Breath::kCorners; ++I)
        Triangles.Add(I);
    NeighFill(Air.shape(NeighFromUnreal(GetOwner()->GetActorLocation())), PuffVertices, PuffNormals, PuffColours);
    Puffs->CreateMeshSection(0, PuffVertices, Triangles, PuffNormals, TArray<FVector2D>(), PuffColours, TArray<FProcMeshTangent>(), false);
    if (UMaterialInterface* Paint = LowPolyMesh::Paint())
        Puffs->SetMaterial(0, Paint);
    Puffs->SetVisibility(false);
}

void UNeighCall::EndPlay(const EEndPlayReason::Type Reason)
{
    if (Activation.IsValid() && FSlateApplication::IsInitialized())
        FSlateApplication::Get().OnApplicationActivationStateChanged().Remove(Activation);
    Silence(CallSound, 0);
    Silence(BreathSound, 0);
    if (Naqeeb)
        Naqeeb->SetTurns(NeighSlice, {});
    Super::EndPlay(Reason);
}

void UNeighCall::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    if (Horse->IsLocallyControlled())
        ReadKeys(*Horse);
    else if (IsHolding())
        LoseInput(TEXT("lost control of the horse"));
    // Nobody holds their breath forever.
    if (IsHolding() && ServerNow() - PressedAt >= neigh::kLongestHold)
        Release();
    // A breath held longer than the rider could, or by a horse nobody controls, goes without a call.
    if (Horse->HasAuthority() && DrawSince >= 0 && (neigh::stale(ServerNow() - DrawSince) || !Horse->GetController()))
    {
        UE_LOG(LogTemp, Display, TEXT("Neigh %s lost its breath on the server: %s"), *Horse->GetName(),
               Horse->GetController() ? TEXT("held too long") : TEXT("nobody controls the horse"));
        DrawSince = -1;
        Horse->ForceNetUpdate();
    }
    if (GetNetMode() != NM_DedicatedServer)
        Perform(*Horse, Delta);
}

void UNeighCall::ReadKeys(AHorseRunner& Horse)
{
    // The Paddock expression owns calling and mouth-release rules while it is
    // present. Do not also sound the general N-key call.
    if (Horse.FindComponentByClass<UPaddockExpressionComponent>())
    {
        if (IsHolding())
            LoseInput(TEXT("Paddock controls took over"));
        return;
    }
    auto* PC = Cast<APlayerController>(Horse.GetController());
    // Menus and text entry show the cursor. They take the breath away rather than release it.
    if (!PC || PC->bShowMouseCursor)
    {
        if (IsHolding())
            LoseInput(PC ? TEXT("a menu opened") : TEXT("lost control of the horse"));
        return;
    }
    if (PC->WasInputKeyJustPressed(EKeys::N))
        Press();
    if (IsHolding() && PC->WasInputKeyJustReleased(EKeys::N))
        Release();
}

void UNeighCall::Press()
{
    if (IsHolding())
        return;
    const double Now = ServerNow();
    const double Ends = ShownCall.Length > 0 ? ShownCall.Ends() : 0;
    if (const char* Why = neigh::drawRefusal(Now, LocalLungs.at(Now), Ends, false))
    {
        LastRefusal = UTF8_TO_TCHAR(Why);
        UE_LOG(LogTemp, Display, TEXT("Neigh %s cannot call: %s"), *GetOwner()->GetName(), *LastRefusal);
        return;
    }
    PressedAt = Now;
    DrawId = DrawId == 255 ? 1 : DrawId + 1;
    ServerDraw(DrawId);
}

void UNeighCall::Release()
{
    if (!IsHolding())
        return;
    const double Now = ServerNow();
    const float Held = float(Now - PressedAt);
    PressedAt = -1;
    NextNonce = NextNonce == 255 ? 1 : NextNonce + 1; // 0 means no press
    PredictedNonce = NextNonce;
    bPredictionPending = true;
    LocalLungs.spend(Now);

    // The rider hears and sees its own call at once. The server may still retune or refuse it.
    FNeighRelease Predicted; // serial 0 until the server answers

    Predicted.Nonce = PredictedNonce;
    Predicted.At = Now;
    Predicted.Strength = float(neigh::strength(Held));
    Predicted.Pitch = float(neigh::voicePitch(Voice));
    Predicted.Length = float(neigh::length(Predicted.Strength));
    Present(Predicted);
    ServerRelease(Held, PredictedNonce);
}

void UNeighCall::LoseInput(const TCHAR* Why)
{
    if (!IsHolding())
        return;
    PressedAt = -1;
    LastLetGo = Why;
    UE_LOG(LogTemp, Display, TEXT("Neigh %s let the breath go without a call: %s"), *GetOwner()->GetName(), Why);
    ServerLetGo();
}

void UNeighCall::ServerDraw_Implementation(uint8 Id)
{
    const double Now = ServerNow();
    const double Ends = Call.Length > 0 ? Call.Ends() : 0;
    // A little grace for jitter, so the rider's own check and the server's agree.
    const double Graced = Now + neigh::kServerGrace;
    if (const char* Why = neigh::drawRefusal(Graced, Lungs.at(Graced), Ends, DrawSince >= 0))
    {
        UE_LOG(LogTemp, Display, TEXT("Neigh refused %s: %s"), *GetOwner()->GetName(), UTF8_TO_TCHAR(Why));
        ClientRefused(UTF8_TO_TCHAR(Why), false, Id);
        return;
    }
    DrawSince = Now;
    GetOwner()->ForceNetUpdate();
}

void UNeighCall::ServerRelease_Implementation(float Held, uint8 Nonce)
{
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    const double Now = ServerNow();
    if (DrawSince < 0)
    {
        UE_LOG(LogTemp, Display, TEXT("Neigh refused %s: not drawing breath"), *Horse->GetName());
        ClientRefused(TEXT("not drawing breath"), true, Nonce);
        return;
    }
    const double Strength = neigh::strength(neigh::heldOnServer(Held, Now - DrawSince));

    // Every other horse's call, as far as the server knows it.
    TArray<UNeighCall*> Calls;
    std::vector<neigh::Other> Others;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
    {
        auto* Other = *It != Horse ? It->FindComponentByClass<UNeighCall>() : nullptr;
        if (!Other || Other->Call.Length <= 0)
            continue;
        neigh::Other Known;
        Known.id = Calls.Num();
        Known.at = Other->Call.At;
        Known.length = Other->Call.Length;
        Known.cutAt = Other->Call.CutAt;
        Known.pitch = Other->Call.Pitch;
        Known.reach = neigh::reach(Other->Call.Strength);
        Known.distance = FVector::Dist(It->GetActorLocation(), Horse->GetActorLocation());
        Others.push_back(Known);
        Calls.Add(Other);
    }
    const neigh::Answer Answer = neigh::answer(Now, Strength, neigh::voicePitch(Voice), Others);
    UNeighCall* Partner = Answer.partner >= 0 ? Calls[Answer.partner] : nullptr;

    if (++Call.Serial == 0) // 0 means no call yet
        Call.Serial = 1;
    Call.Nonce = Nonce;
    Call.Kind = uint8(Answer.kind);
    Call.At = Now;
    Call.CutAt = -1;
    Call.Strength = float(Strength);
    Call.Pitch = float(Answer.pitch);
    Call.Length = float(Answer.length);
    Call.Partner = Partner ? Partner->GetOwner() : nullptr;
    DrawSince = -1;
    Lungs.spend(Now);
    UE_LOG(LogTemp, Display, TEXT("Neigh %s called: %s, strength %.2f, pitch %.2f, %.2f s (call %u)%s%s"), *Horse->GetName(),
           NeighKindName(Call.Kind), Call.Strength, Call.Pitch, Call.Length, Call.Serial, Partner ? TEXT(" with ") : TEXT(""),
           Partner ? *Partner->GetOwner()->GetName() : TEXT(""));
    // The mouth opens before anyone hears the call.
    MouthOpened.Broadcast(*this, Call);
    if (Answer.kind == neigh::Kind::Interrupt && Partner)
        Partner->CutShort(Now);
    Horse->ForceNetUpdate();
    // A listen server or standalone game shows its own state; OnRep runs only on clients.
    if (GetNetMode() != NM_DedicatedServer)
        OnRep_Call();
}

void UNeighCall::ServerLetGo_Implementation()
{
    if (DrawSince < 0)
        return;
    DrawSince = -1;
    UE_LOG(LogTemp, Display, TEXT("Neigh %s let the breath go without a call"), *GetOwner()->GetName());
    GetOwner()->ForceNetUpdate();
}

void UNeighCall::CutShort(double Now)
{
    if (Call.CutAt >= 0 || !Call.Length)
        return;
    Call.CutAt = Now;
    UE_LOG(LogTemp, Display, TEXT("Neigh %s was cut short (call %u)"), *GetOwner()->GetName(), Call.Serial);
    GetOwner()->ForceNetUpdate();
    if (GetNetMode() != NM_DedicatedServer)
        OnRep_Call();
}

void UNeighCall::ClientRefused_Implementation(const FString& Reason, bool bRelease, uint8 Id)
{
    ServerRefusal = Reason;
    UE_LOG(LogTemp, Display, TEXT("Neigh server refused %s: %s"), *GetOwner()->GetName(), *Reason);
    // A refused draw only ends that breath. The call after it is refused separately.
    if (!bRelease)
    {
        if (Id == DrawId)
            PressedAt = -1;
        return;
    }
    if (bPredictionPending && Id == PredictedNonce)
    {
        // Take back the call the rider already heard.
        bPredictionPending = false;
        ++SoundTicket;
        LocalLungs.left = FMath::Min<double>(neigh::kBreaths, LocalLungs.left + 1);
        Air.cut();
        Silence(CallSound, .08f);
        ShownCall = FNeighRelease();
    }
}

void UNeighCall::OnRep_Call()
{
    if (GetNetMode() == NM_DedicatedServer)
        return;
    const auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    if (Call.Serial != VoicedSerial)
    {
        const double Age = ServerNow() - Call.At;
        if (Horse->IsLocallyControlled() && Call.Nonce != 0)
        {
            // Every call of the rider's own horse began as its prediction. Never voice one twice.
            VoicedSerial = Call.Serial;
            if (bPredictionPending && Call.Nonce == PredictedNonce)
            {
                // The server's answer to the latest press: retune it and take its length.
                bPredictionPending = false;
                const double At = ShownCall.At;
                ShownCall = Call;
                ShownCall.At = At;
                ShownCall.CutAt = -1;
                if (CallSound && CallSoundPitch > 0)
                    CallSound->SetPitchMultiplier(Call.Pitch / CallSoundPitch);
                CallSoundEnds = GetWorld()->GetTimeSeconds() + FMath::Max(0., Call.Length - (ServerNow() - At));
            }
        }
        else if (neigh::shouldVoice(HasBegunPlay(), Call.Serial, VoicedSerial, Age))
        {
            VoicedSerial = Call.Serial;
            ++Voiced;
            UE_LOG(LogTemp, Display, TEXT("Neigh heard call %u of %s: %s, strength %.2f, age %.2f s"), Call.Serial, *Horse->GetName(),
                   NeighKindName(Call.Kind), Call.Strength, Age);
            Present(Call);
        }
        else
        {
            UE_LOG(LogTemp, Display, TEXT("Neigh %s call %u of %s: %s"), HasBegunPlay() ? TEXT("missed") : TEXT("joined after"),
                   Call.Serial, *Horse->GetName(), HasBegunPlay() ? TEXT("too old to voice") : TEXT("released before this peer arrived"));
            VoicedSerial = Call.Serial;
        }
    }
    // Someone cut the call this peer is showing.
    if (Call.CutAt >= 0 && ShownCall.Serial != 0 && ShownCall.Serial == Call.Serial && ShownCall.Length > 0 && ShownCall.CutAt < 0)
    {
        // Keep the cut on the shown call's own timeline, which may be the rider's prediction.
        ShownCall.CutAt = ShownCall.At + (Call.CutAt - Call.At);
        ++SoundTicket;
        Air.cut();
        Silence(CallSound, .08f);
        UE_LOG(LogTemp, Display, TEXT("Neigh call %u of %s was cut short"), Call.Serial, *Horse->GetName());
    }
}

bool UNeighCall::Muzzle(FVector& At, FVector& Forward) const
{
    const auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    if (Naqeeb && HeadBone != INDEX_NONE && Naqeeb->GetSkeletalMeshAsset() == Model)
    {
        const FTransform Head = Naqeeb->GetBoneTransform(HeadBone);
        At = Head.TransformPosition(MuzzleInHead);
        Forward = Head.TransformVectorNoScale(NostrilInHead).GetSafeNormal();
        return true;
    }
    At = Horse->GetActorLocation() + Horse->GetActorForwardVector() * 150 + FVector(0, 0, 40);
    Forward = (Horse->GetActorForwardVector() - FVector(0, 0, .35)).GetSafeNormal();
    return false;
}

void UNeighCall::Present(const FNeighRelease& Showing)
{
    if (GetNetMode() == NM_DedicatedServer)
        return;
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    ShownCall = Showing;
    const double Strength = Showing.Strength;

    // Breath out of the nostrils and a ring at the hooves, the moment the mouth opens.
    FVector At, Forward;
    Muzzle(At, Forward);
    Air.dropWisps();
    Air.exhale(NeighFromUnreal(At), NeighFromUnreal(Forward), Strength, neigh::puffs(Strength));
    const FVector Feet = Horse->GetActorLocation() - FVector(0, 0, Horse->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
    Air.ripple(NeighFromUnreal(Feet), neigh::ring(Strength));
    bShowingDraw = false;
    Silence(BreathSound, .05f);

    VoiceCall(Showing);

    // Every horse in earshot turns its ears to the caller, on this peer.
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        if (*It != Horse && FVector::Dist(It->GetActorLocation(), Horse->GetActorLocation()) <= neigh::reach(Strength))
            if (auto* Listener = It->FindComponentByClass<UNeighCall>())
                Listener->Hear(*Horse, Showing);
}

bool UNeighCall::InEarshot(double Reach) const
{
    const APlayerController* PC = GetWorld()->GetFirstPlayerController();
    if (!PC)
        return false;
    FVector Eye;
    FRotator Facing;
    PC->GetPlayerViewPoint(Eye, Facing);
    return FVector::Dist(Eye, GetOwner()->GetActorLocation()) <= Reach + 1000;
}

void UNeighCall::VoiceCall(const FNeighRelease& Showing)
{
    const uint32 Ticket = ++SoundTicket;
    Silence(CallSound, .05f);
    if (!Audible() || !InEarshot(neigh::reach(Showing.Strength)))
        return;
    // Resample the selected recording off the game thread.
    const double Strength = Showing.Strength, Pitch = Showing.Pitch, Length = Showing.Length;
    // The nonce is available during prediction and on the remote peers.
    const uint32 Seed = Showing.Nonce ? Showing.Nonce : Showing.Serial;
    TWeakObjectPtr<UNeighCall> Weak(this);
    Async(EAsyncExecution::ThreadPool, [Weak, Ticket, Strength, Pitch, Length, Seed] {
        std::vector<int16_t> Pcm = neigh::whinny(Strength, Pitch, Length, Seed);
        AsyncTask(ENamedThreads::GameThread, [Weak, Ticket, Pitch, Pcm = MoveTemp(Pcm)] {
            UNeighCall* Self = Weak.Get();
            if (Self && Self->SoundTicket == Ticket)
                Self->PlayCall(Pcm, float(Pitch));
        });
    });
}

void UNeighCall::PlayCall(const std::vector<int16_t>& Pcm, float RecordedPitch)
{
    if (ShownCall.Length <= 0 || ShownCall.CutAt >= 0)
        return;
    // Start where the breath and the head already are, so the trill lines up with the sound.
    const double Into = FMath::Clamp(ServerNow() - ShownCall.At, 0., double(ShownCall.Length));
    const int32 Skip = FMath::Min(int32(Into * neigh::kSampleRate), int32(Pcm.size()));
    if (int32(Pcm.size()) - Skip < neigh::kSampleRate / 20)
        return;
    const double Strength = ShownCall.Strength;
    Sound(TArray<int16>(reinterpret_cast<const int16*>(Pcm.data()) + Skip, int32(Pcm.size()) - Skip), float(ShownCall.Length - Into),
          float(neigh::loudness(Strength)), float(neigh::reach(Strength)), CallSound);
    CallSoundPitch = RecordedPitch;
    if (CallSound && ShownCall.Pitch != RecordedPitch)
        CallSound->SetPitchMultiplier(ShownCall.Pitch / RecordedPitch);
    CallSoundEnds = GetWorld()->GetTimeSeconds() + (ShownCall.Length - Into);
}

void UNeighCall::Hear(const AHorseRunner& Caller, const FNeighRelease& Calling)
{
    Heard = const_cast<AHorseRunner*>(&Caller);
    HeardFor = Calling.Strength > 0 ? 2.2 : 1.4;
    HeardUntil = GetWorld()->GetTimeSeconds() + HeardFor;
}

void UNeighCall::ShowDraw(bool bDrawing)
{
    if (bDrawing == bShowingDraw)
        return;
    bShowingDraw = bDrawing;
    if (!bDrawing)
    {
        Air.dropWisps();
        Silence(BreathSound, .12f);
        return;
    }
    if (!Audible())
        return;
    static const std::vector<int16_t> Inhale = neigh::inhale(neigh::kLongestHold);
    Sound(TArray<int16>(reinterpret_cast<const int16*>(Inhale.data()), int32(Inhale.size())), float(neigh::kLongestHold), .3f, 1500,
          BreathSound);
    BreathSoundEnds = GetWorld()->GetTimeSeconds() + neigh::kLongestHold;
}

void UNeighCall::Sound(const TArray<int16>& Pcm, float Seconds, float Gain, float Reach, TObjectPtr<UAudioComponent>& Slot)
{
    Silence(Slot, .05f);
    const float Level = Volume();
    if (!Audible() || Gain <= 0 || Pcm.IsEmpty())
        return;
    auto* Wave = NewObject<USoundWaveProcedural>(this);
    Wave->SetSampleRate(neigh::kSampleRate);
    Wave->NumChannels = 1;
    Wave->Duration = Seconds;
    Wave->bLooping = false;
    Wave->QueueAudio(reinterpret_cast<const uint8*>(Pcm.GetData()), Pcm.Num() * sizeof(int16));

    auto* Audio = NewObject<UAudioComponent>(GetOwner());
    Audio->bAutoActivate = false;
    Audio->bAutoDestroy = true;
    Audio->SetSound(Wave);
    // The call comes from the horse's head, and a louder call carries further.
    Audio->bOverrideAttenuation = true;
    FSoundAttenuationSettings& Range = Audio->AttenuationOverrides;
    Range.bAttenuate = true;
    Range.bSpatialize = true;
    Range.AttenuationShape = EAttenuationShape::Sphere;
    Range.AttenuationShapeExtents = FVector(400, 0, 0);
    Range.FalloffDistance = FMath::Max(100.f, Reach - 400);
    // Square the slider, so the audible change spreads over its whole travel.
    Audio->SetVolumeMultiplier(Gain * Level * Level);
    if (Naqeeb && HeadBone != INDEX_NONE)
        Audio->SetupAttachment(Naqeeb, Model->GetRefSkeleton().GetBoneName(HeadBone));
    else
        Audio->SetupAttachment(GetOwner()->GetRootComponent());
    Audio->RegisterComponent();
    Audio->Play();
    Slot = Audio;
}

bool UNeighCall::Audible() const
{
    // -nosound and headless peers have no audio device. Everything else still shows the call.
    return Volume() > 0 && GetWorld()->GetAudioDeviceRaw();
}

void UNeighCall::Silence(TObjectPtr<UAudioComponent>& Slot, float Fade)
{
    if (!Slot)
        return;
    if (Fade > 0)
        Slot->FadeOut(Fade, 0);
    else
        Slot->Stop();
    Slot = nullptr;
}

void UNeighCall::Perform(AHorseRunner& Horse, float Delta)
{
    if (!Naqeeb)
    {
        // RideNaqeeb registers its mesh when the horse is ready. Without it only the breath shows.
        Naqeeb = Horse.FindComponentByClass<UNaqeebMesh>();
        if (Naqeeb)
            Naqeeb->AddTickPrerequisiteComponent(this);
    }
    // The wardrobe can swap the horse for its classic model at any time.
    if (Naqeeb && Model != Naqeeb->GetSkeletalMeshAsset())
    {
        Model = Naqeeb->GetSkeletalMeshAsset();
        HeadBone = INDEX_NONE;
        if (Model && Bones.setup(UNaqeebMesh::RestJoints(*Model)))
        {
            const FReferenceSkeleton& Skeleton = Model->GetRefSkeleton();
            HeadBone = Skeleton.FindBoneIndex(TEXT("Head"));
            FTransform Rest = FTransform::Identity;
            for (int32 Bone = HeadBone; Bone != INDEX_NONE; Bone = Skeleton.GetParentIndex(Bone))
                Rest = Rest * Skeleton.GetRefBonePose()[Bone];
            // The nostrils, as DateGrove's bite finds the lips: below and ahead of the head joint.
            MuzzleInHead = Rest.InverseTransformPosition(Rest.GetLocation() + FVector(-27.6, 0, -36));
            NostrilInHead = Rest.InverseTransformVectorNoScale(FVector(-1, 0, -.35).GetSafeNormal());
        }
        else if (Model)
            UE_LOG(LogTemp, Error, TEXT("Neigh cannot find Naqeeb's head and ears, so calls show only as breath"));
    }

    const double Now = ServerNow();
    const double Local = GetWorld()->GetTimeSeconds();
    const float Draw = DrawAmount();
    ShowDraw(Draw > 0);
    if (Draw > 0 && Local >= NextWisp)
    {
        FVector At, Forward;
        Muzzle(At, Forward);
        Air.wisp(NeighFromUnreal(At), NeighFromUnreal(Forward));
        NextWisp = Local + .12;
    }
    if (CallSound && Local >= CallSoundEnds)
        Silence(CallSound, .05f);
    if (BreathSound && Local >= BreathSoundEnds)
        Silence(BreathSound, .05f);

    Air.step(Delta);
    const bool bBusy = Air.busy();
    if (Puffs && (bBusy || bMeshBusy))
    {
        NeighFill(Air.shape(NeighFromUnreal(Horse.GetActorLocation())), PuffVertices, PuffNormals, PuffColours);
        Puffs->UpdateMeshSection(0, PuffVertices, PuffNormals, TArray<FVector2D>(), PuffColours, TArray<FProcMeshTangent>());
        Puffs->SetVisibility(bBusy);
        bMeshBusy = bBusy;
    }

    if (const AActor* Source = Heard.Get())
    {
        // The actor faces +X and the model -X: turn the direction half way round.
        const FVector To = Horse.GetActorTransform().InverseTransformVectorNoScale(Source->GetActorLocation() - Horse.GetActorLocation());
        Bearing = float(neigh::bearing({-To.X, -To.Y, To.Z}));
    }
    if (!Naqeeb)
        return;
    neigh::Moment Moment;
    Moment.draw = Draw;
    if (ShownCall.Length > 0)
    {
        Moment.since = Now - ShownCall.At;
        Moment.length = ShownCall.Length;
        Moment.strength = ShownCall.Strength;
        Moment.cut = ShownCall.CutAt >= 0 ? Now - ShownCall.CutAt : -1;
    }
    Moment.listen = Listening();
    Moment.bearing = Bearing;
    Naqeeb->SetTurns(NeighSlice, Bones.pose(Moment));
}
