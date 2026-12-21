#pragma once

#include "CoreMinimal.h"
#include "Foundation/PastureFeature.h"
#include "GameFramework/Actor.h"
#include "Features/LearnedBehaviour/ControlledBehaviour.h"
#include "LearnedBehaviourActor.generated.h"

class UStaticMeshComponent;
class UTextRenderComponent;

// An opt-in authority-owned store. No input RPC or aggregate-to-event conversion:
// only a simulation which has actually observed an action can submit evidence.
UCLASS(NotPlaceable)
class HORSEGAME_API ALearnedBehaviourEvidence : public AActor
{
    GENERATED_BODY()
public:
    ALearnedBehaviourEvidence();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
    static ALearnedBehaviourEvidence* Find(const UWorld* World);

    // Authority only. Motion validates identity and position; the caller must
    // independently establish that the action occurred. Failed disk writes
    // reject the event without changing either the live state or replication.
    bool RecordObserved(const populationmotion::Ledger& Motion, const learnedbehaviour::Event& Event);
    const learnedbehaviour::Ledger& Evidence() const { return Ledger; }
    bool IsReady() const { return bReady; }
    bool IsControlledExperiment() const { return bControlled; }
    bool DestroyControlledShelter();

private:
    UPROPERTY(ReplicatedUsing = OnRep_Evidence)
    bool bControlled = false;

    UPROPERTY(ReplicatedUsing = OnRep_Evidence)
    FString SerializedEvidence;

    UFUNCTION()
    void OnRep_Evidence();

    bool Persist(const FString& Data) const;
    void RefreshFixture();

    UPROPERTY()
    TArray<TObjectPtr<UStaticMeshComponent>> FixtureParts;
    UPROPERTY()
    TObjectPtr<UTextRenderComponent> FixtureLabel;
    learnedbehaviour::Ledger Ledger;
    FString SavePath;
    bool bReady = false;
    float ExperimentElapsed = 0;
    TUniquePtr<learnedbehaviour::ControlledBehaviour> Experiment;
};

UCLASS()
class HORSEGAME_API ULearnedBehaviourFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;
};
