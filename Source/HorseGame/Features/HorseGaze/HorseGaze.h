#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Features/HorseGaze/Gaze.h"
#include "Foundation/PastureFeature.h"
#include "HorseGaze.generated.h"

class AHorseRunner;
class UNaqeebMesh;
class USkeletalMesh;

UCLASS()
class UHorseGazeFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    UHorseGazeFeature();
    virtual void HorseReady(AHorseRunner& Horse) override;

    // Server: every horse that arrives from now on starts holding this look until its rider looks
    // elsewhere. A staged scene or a probe uses it so late joiners find a look already held.
    void HoldOnArrival(float YawDegrees, float PitchDegrees) { ArrivalHold = horsegaze::Aim{YawDegrees, PitchDegrees}; }
    TOptional<horsegaze::Aim> ArrivalHold;
};

// The gaze every peer sees, in whole degrees relative to the body.
USTRUCT()
struct FHorseGazeAim
{
    GENERATED_BODY()

    UPROPERTY()
    int8 Yaw = 0;

    UPROPERTY()
    int8 Pitch = 0;

    bool operator==(const FHorseGazeAim& Other) const { return Yaw == Other.Yaw && Pitch == Other.Pitch; }
    bool operator!=(const FHorseGazeAim& Other) const { return !(*this == Other); }
    horsegaze::Aim ToAim() const { return {double(Yaw), double(Pitch)}; }
    static FHorseGazeAim From(horsegaze::Aim Aim);
};

// One frame of the rider's look controls, as the mouse gives them.
struct FHorseGazeInput
{
    bool bHold = false;           // right mouse button
    FVector2D Mouse = FVector2D::ZeroVector; // Unreal's mouse axes this frame; +Y is up
};

// Hold the right mouse button and move the mouse to look around; release to ease home. The head
// turns first, the ears follow, and the body keeps its course. The rider sends the look to the
// server, which clamps it and replicates it to every peer, including late joiners.
UCLASS()
class UHorseGaze : public UActorComponent
{
    GENERATED_BODY()
public:
    UHorseGaze();
    virtual void BeginPlay() override;
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    static UHorseGaze* Find(const AActor* Horse);

    // Server: hold a look until the rider looks somewhere else. Clamped to the neck's arc.
    // MeadowReview's look-back can call HoldToward(camera or friend) here instead of turning the body.
    void Hold(float YawDegrees, float PitchDegrees);
    void HoldToward(const FVector& WorldPoint);
    // Server: ease home.
    void Release() { Hold(0, 0); }

    // The look the server last accepted.
    horsegaze::Aim Accepted() const { return Aim.ToAim(); }
    // The look this peer is easing toward: the rider's own intent while it waits for the server.
    horsegaze::Aim Target() const;
    // The eased look this peer shows, relative to the body.
    horsegaze::Aim Shown() const { return Follow.shown(); }
    // The look this peer found when the horse first reached it, shown at once rather than eased.
    horsegaze::Aim ArrivalAim() const { return Arrival; }
    bool ArrivedLooking() const { return Arrival.yaw != 0 || Arrival.pitch != 0; }
    // This peer has shown the horse at least once.
    bool Placed() const { return bPlaced; }

    // Why the server would refuse a request, or null.
    static const TCHAR* Refusal(float Yaw, float Pitch);

    // The owning rider's controls for one frame. The component reads the mouse itself; probes set
    // Scripted to drive the same path. A menu, a shown cursor or lost focus always lets go.
    TOptional<FHorseGazeInput> Scripted;

    UFUNCTION(Server, Reliable)
    void ServerAim(float Yaw, float Pitch);

    // Set on the rider for the server's last refusal.
    FString LastRefusal;
    int32 Refusals = 0;

    // Fewest seconds between the rider's updates to the server.
    static constexpr float SendInterval = 1.f / 15;

private:
    UFUNCTION(Client, Reliable)
    void ClientRefused(const FString& Reason);

    UFUNCTION()
    void OnRep_Aim();

    void Steer(AHorseRunner& Horse, float Delta);
    void Pose(AHorseRunner& Horse, float Delta);

    UPROPERTY(ReplicatedUsing=OnRep_Aim)
    FHorseGazeAim Aim;

    UPROPERTY()
    TObjectPtr<UNaqeebMesh> Naqeeb;

    UPROPERTY()
    TObjectPtr<USkeletalMesh> Model;

    horsegaze::Poser Poser;
    horsegaze::Follow Follow;

    // Rider only.
    horsegaze::Aim Intent;  // where the rider is looking right now
    TOptional<FHorseGazeAim> Sent; // last request not yet acknowledged
    float SendWait = 0;
    float SentAge = 0;
    bool bHeld = false;
    bool bOwned = false; // the rider's look, not a server hold, until a release reaches the server

    bool bPlaced = false;
    horsegaze::Aim Arrival;
};
