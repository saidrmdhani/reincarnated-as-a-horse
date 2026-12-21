#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Features/Neigh/Breath.h"
#include "Features/Neigh/Pose.h"
#include "Foundation/PastureFeature.h"
#include "Neigh.generated.h"

class AHorseRunner;
class UAudioComponent;
class UNaqeebMesh;
class UProceduralMeshComponent;
class USkeletalMesh;

UCLASS()
class UNeighFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    UNeighFeature();
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void HorseReady(AHorseRunner& Horse) override;

private:
    uint8 NextVoice = 0; // server
};

// One released call, as the server decided it. Times are server seconds.
USTRUCT()
struct FNeighRelease
{
    GENERATED_BODY()

    // Counts releases. Each peer voices a new one once, if it is fresh.
    UPROPERTY()
    uint16 Serial = 0;

    // The rider's number for the press, so it never voices its own call twice.
    UPROPERTY()
    uint8 Nonce = 0;

    UPROPERTY()
    uint8 Kind = 0; // neigh::Kind

    UPROPERTY()
    double At = 0;

    // When another horse cut the call short, otherwise negative.
    UPROPERTY()
    double CutAt = -1;

    UPROPERTY()
    float Strength = 0; // 0 for a tap, up to 1 for a full breath

    UPROPERTY()
    float Pitch = 1;

    UPROPERTY()
    float Length = 0;

    // The horse this call cut short or joined.
    UPROPERTY()
    TObjectPtr<AActor> Partner;

    double Ends() const { return CutAt >= 0 ? CutAt : At + Length; }
};

// N to call. A tap is a short call; hold to draw a breath and release it for a longer, louder call
// that carries further. A tap during another horse's call cuts it short and a held release joins it
// in harmony. The rider sees and hears its own call at once, the server decides, and every peer
// voices each release once from the replicated result. Witnesses see the breath being drawn, the
// head toss with its trill, puffs from the nostrils and a ring on the ground, and their own horse's
// ears turn towards the caller, so a call reads with the sound off.
UCLASS()
class HORSEGAME_API UNeighCall : public UActorComponent
{
    GENERATED_BODY()
public:
    UNeighCall();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    // The owning rider's input, as the N key gives it.
    void Press();
    void Release();
    // A menu, lost focus or lost control. A breath being drawn goes without a call.
    void LoseInput(const TCHAR* Why);
    bool IsHolding() const { return PressedAt >= 0; }

    // Id numbers the press, so a late refusal never ends a newer breath.
    UFUNCTION(Server, Reliable)
    void ServerDraw(uint8 Id);
    UFUNCTION(Server, Reliable)
    void ServerRelease(float Held, uint8 Nonce);
    UFUNCTION(Server, Reliable)
    void ServerLetGo();

    // Server only. The mouth opens for a call, before anyone hears it. The mouth interaction
    // (issue #8) drops whatever the horse holds in its teeth here.
    DECLARE_MULTICAST_DELEGATE_TwoParams(FMouthOpened, UNeighCall&, const FNeighRelease&);
    FMouthOpened MouthOpened;

    const FNeighRelease& LatestCall() const { return Call; }
    // Server seconds when the current breath started, negative when none is being drawn. On the
    // rider this is its own prediction.
    double DrawingSince() const;
    // Breath drawn so far, 0 to 1. Zero during a tap.
    float DrawAmount() const;
    double ServerNow() const;
    uint8 GetVoice() const { return Voice; }

    // What this peer showed: calls it voiced for this horse, the breath and the ears.
    int32 Voiced = 0;
    const neigh::Breath& GetBreath() const { return Air; }
    const FNeighRelease& Shown() const { return ShownCall; }
    // Degrees about up from straight ahead to the call this horse listens to, and how intently.
    float ListenBearing() const { return Bearing; }
    float Listening() const;
    TWeakObjectPtr<AActor> ListeningTo() const { return Heard; }

    // Set on the rider for its last refused press, and when the server refused one.
    FString LastRefusal;
    FString ServerRefusal;
    // Why the rider last let a breath go without calling.
    FString LastLetGo;

    // The listener's volume, 0 to 1, from neigh.Volume or -NeighVolume=.
    static float Volume();

private:
    UFUNCTION()
    void OnRep_Call();
    friend class UNeighFeature;

    UFUNCTION(Client, Reliable)
    void ClientRefused(const FString& Reason, bool bRelease, uint8 Id);

    void CutShort(double Now);
    void Present(const FNeighRelease& Showing);
    void VoiceCall(const FNeighRelease& Showing);
    void PlayCall(const std::vector<int16_t>& Pcm, float SynthPitch);
    bool InEarshot(double Reach) const;
    void Hear(const AHorseRunner& Caller, const FNeighRelease& Calling);
    void ShowDraw(bool bDrawing);
    void ReadKeys(AHorseRunner& Horse);
    void Perform(AHorseRunner& Horse, float Delta);
    void Sound(const TArray<int16>& Pcm, float Seconds, float Gain, float Reach, TObjectPtr<UAudioComponent>& Slot);
    void Silence(TObjectPtr<UAudioComponent>& Slot, float Fade);
    bool Audible() const;
    bool Muzzle(FVector& At, FVector& Forward) const;

    UPROPERTY(ReplicatedUsing = OnRep_Call)
    FNeighRelease Call;

    // Server seconds when the breath being drawn started, negative when none. The rider predicts.
    UPROPERTY(Replicated)
    double DrawSince = -1;

    UPROPERTY(Replicated)
    uint8 Voice = 0;

    // Server.
    neigh::Lungs Lungs;

    // Rider.
    neigh::Lungs LocalLungs;
    double PressedAt = -1;
    uint8 NextNonce = 0;
    uint8 PredictedNonce = 0;
    uint8 DrawId = 0;
    bool bPredictionPending = false; // the rider's call, before the server answers
    FDelegateHandle Activation;

    // Every peer that renders.
    uint16 VoicedSerial = 0;
    FNeighRelease ShownCall;
    neigh::Breath Air;
    neigh::Body Bones;
    double NextWisp = 0;
    bool bShowingDraw = false;
    bool bMeshBusy = false;
    TWeakObjectPtr<AActor> Heard;
    double HeardUntil = 0, HeardFor = 1;
    float Bearing = 0;
    FVector MuzzleInHead = FVector::ZeroVector, NostrilInHead = -FVector::ForwardVector;
    int32 HeadBone = INDEX_NONE;
    TArray<FVector> PuffVertices, PuffNormals;
    TArray<FColor> PuffColours;

    UPROPERTY()
    TObjectPtr<UNaqeebMesh> Naqeeb;

    UPROPERTY()
    TObjectPtr<USkeletalMesh> Model;

    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Puffs;

    UPROPERTY()
    TObjectPtr<UAudioComponent> CallSound;

    UPROPERTY()
    TObjectPtr<UAudioComponent> BreathSound;

    double CallSoundEnds = 0, BreathSoundEnds = 0;
    float CallSoundPitch = 0; // the pitch the playing call was synthesised at
    uint32 SoundTicket = 0; // a call synthesised for an older ticket is dropped
};
