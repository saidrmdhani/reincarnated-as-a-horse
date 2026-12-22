#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Features/DateGrove/BellyDance.h"
#include "Features/DateGrove/Dates.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "DateGrove.generated.h"

class UBoxComponent;
class UNaqeebMesh;
class UProceduralMeshComponent;
class USkeletalMesh;
class UTextRenderComponent;

// Four date palms around a carpet and a tray of dates. The server spawns it and owns the dates.
// Each client builds the shapes from Palms.h, so only the number of bunches replicates.
UCLASS()
class HORSEGAME_API ADateGrove : public AActor
{
    GENERATED_BODY()
public:
    ADateGrove();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    // Where the tray stands on a map. Unset where no spot has been checked for level, clear ground.
    static TOptional<FVector> Spot(const FString& MapName);
    static ADateGrove* Find(const UWorld* World);

    // Server only. False when the tray is empty.
    bool TakeBunch();
    int32 GetBunches() const { return Bunches; }

    // Shows a line above the tray on this client for a moment.
    void Say(const FString& Line);

private:
    UFUNCTION()
    void OnRep_Bunches();

    void Build();
    void UpdateSign();

    UPROPERTY(ReplicatedUsing = OnRep_Bunches)
    uint8 Bunches = dategrove::kFullTray;

    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Shapes;

    UPROPERTY()
    TObjectPtr<UTextRenderComponent> Sign;

    UPROPERTY()
    TObjectPtr<UTextRenderComponent> SignShade; // behind the sign

    dategrove::Tray Tray; // server
    FString SignText, Said;
    double SaidUntil = 0;
};

// Lets a horse eat a date with T and belly dance afterwards. The rider sees the bite at once, the
// server decides, and every peer plays the dance from the replicated time of the bite. The dance
// never holds the horse: riding off or jumping ends it.
UCLASS()
class HORSEGAME_API UDateEater : public UActorComponent
{
    GENERATED_BODY()
public:
    UDateEater();
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    // A press of T on the owning client, as the key does.
    void PressEat();

    UFUNCTION(Server, Reliable)
    void ServerEat();

    // Why this horse may not eat now, or null. Slack from 0 to 1 widens the limits for the server.
    const char* Refusal(double Slack = 0) const;

    // Server time of the bite that this horse is still enjoying, or negative.
    double GetEatenAt() const { return EatenAt; }

    // Set on the rider for its last refusal.
    FString LastRefusal;
    bool bServerRefused = false;

private:
    UFUNCTION(Client, Reliable)
    void ClientRefused(const FString& Reason);

    UFUNCTION()
    void OnRep_EatenAt();

    double ServerNow() const;
    bool IsLeaving() const;
    void Refuse(const FString& Reason);
    void Perform(float Delta);

    UPROPERTY(ReplicatedUsing = OnRep_EatenAt)
    double EatenAt = -1;

    UPROPERTY()
    TObjectPtr<UNaqeebMesh> Naqeeb;

    UPROPERTY()
    TObjectPtr<USkeletalMesh> Model; // the one that Dancer was set up for

    dategrove::Dancer Dancer;
    double Predicted = -1; // the rider's own bite until the server answers
    double Shown = -1; // the bite being played on this client
    float Presence = 0; // fades the performance out when the horse leaves
};

// Pine Valley includes the grove. The arena keeps its opt-in fixture.
UCLASS()
class HORSEGAME_API UDateGroveFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    UDateGroveFeature() { bEnabledByDefault = true; }
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void HorseReady(AHorseRunner& Horse) override;
};
