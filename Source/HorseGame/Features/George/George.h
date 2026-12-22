#pragma once

#include "CoreMinimal.h"
#include "Features/George/Farm.h"
#include "Features/George/Routine.h"
#include "Features/PaddockToys/PaddockToys.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "George.generated.h"

class UProceduralMeshComponent;

// george::State on the wire. Every peer works out the rest from this and the server's clock.
USTRUCT()
struct FGeorgeNews
{
    GENERATED_BODY()

    UPROPERTY()
    uint8 Chore = 0;
    UPROPERTY()
    uint8 Act = 0;
    UPROPERTY()
    double Since = 0;
    UPROPERTY()
    FVector From = FVector::ZeroVector;
    UPROPERTY()
    FVector To = FVector::ZeroVector;
    UPROPERTY()
    float YawFrom = 0;
    UPROPERTY()
    float Yaw = 0;
    UPROPERTY()
    double Strode = 0;
    UPROPERTY()
    FVector Gaze = FVector::ZeroVector;
    UPROPERTY()
    uint8 Target = george::kNothing;
    UPROPERTY()
    uint8 Carrying = george::kNothing;
    UPROPERTY()
    bool bFed = false;
    UPROPERTY()
    bool bMended = false;
    UPROPERTY()
    int32 Day = 0;
};

// An apple, the bucket or the toolbox. A horse can bite it like a bale until George has it in hand.
// Number is the george::Prop plus one.
UCLASS(NotPlaceable)
class HORSEGAME_API AGeorgeProp : public APaddockToy
{
    GENERATED_BODY()
public:
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    virtual void OnRep_ReplicatedMovement() override;
    virtual int32 GripCount() const override { return bCarried ? 0 : 1; }
    virtual void ResetToy() override;
    virtual bool Rescue() override;
    virtual void Kick(FVector Impulse, FVector Contact) override;
    virtual bool CountsAsBalanceBale() const override { return false; }

    int32 Which() const { return Number - 1; }
    bool IsCarried() const { return bCarried; }

    // Every peer. In hand it has no physics or collision and follows Carry.
    void SetCarried(bool bNow);
    void Carry(const FTransform& Hand);
    // Server only. Leaves George's hands, or the crate, for a place on the ground or in the crate.
    // bStill keeps it exactly there until a horse bites or kicks it.
    void PutDown(const FVector& At, bool bStill);
    // Server only. True once after a field reset took it out of George's hands.
    bool WasTakenAway();

    UFUNCTION()
    void OnRep_Still();

private:
    bool bCarried = false, bTakenAway = false;
    // True while it waits exactly where George put it. It is not simulated until something touches it.
    UPROPERTY(ReplicatedUsing = OnRep_Still)
    bool bStill = false;

    void ApplyPhysics();      // simulation and collision from bCarried and bStill
    void SetStill(bool bNow); // server
    void WakeIfTouched();     // server: a horse or a moving toy has reached a still prop
};

// The farmer. The server spawns one and runs his day. Horses pass straight through him, so he can
// never block or trap a rider.
UCLASS()
class HORSEGAME_API AGeorge : public AActor
{
    GENERATED_BODY()
public:
    AGeorge();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    static AGeorge* Find(const UWorld* World);
    static double ServerNow(const UWorld& World);
    // One of his props on this machine, or null before it replicates.
    static AGeorgeProp* FindProp(const UWorld* World, int32 Which);

    // The latest news on this machine.
    george::State GetState() const;

private:
    george::Seen Look() const; // server
    void Decide(double Now);   // server
    void Build();              // clients
    void Draw(double Now);     // clients
    UProceduralMeshComponent* AddPart(const lowpoly::Shape& Shape, bool bShadow = true);

    UPROPERTY(Replicated)
    FGeorgeNews News;

    UPROPERTY()
    TArray<TObjectPtr<UProceduralMeshComponent>> Parts; // one for each george::Part
    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Rail; // the loose one
    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Oats;

    FVector RailBase = FVector::ZeroVector, OatsBase = FVector::ZeroVector; // on the ground, set by Build
    double NextFarPose = 0; // while far away and unseen, he is posed twice a second

    george::Day Day; // server
};

// Opt-in: add George to -PastureFeatures with PaddockField, PaddockToys and PaddockMouth, on the
// server and every client. Without it the field is unchanged.
UCLASS()
class HORSEGAME_API UGeorgeFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;

private:
    void BuildYard(UWorld& World); // every peer: collision, and shapes where there is a screen
};
