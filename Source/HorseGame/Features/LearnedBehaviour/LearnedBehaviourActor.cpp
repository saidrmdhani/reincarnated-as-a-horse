#include "Features/LearnedBehaviour/LearnedBehaviourActor.h"

#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
// ASCII journal: at most 24 KiB on disk and 24,576 characters when replicated.
// This bounds a single replicated property even if individual records are long.
constexpr int32 MaxEvidenceBytes = 24 * 1024;
constexpr size_t MaxEvidenceEvents = 4096;
}

void ULearnedBehaviourFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() != NM_Client && !ALearnedBehaviourEvidence::Find(&World))
        World.SpawnActor<ALearnedBehaviourEvidence>();
}

ALearnedBehaviourEvidence::ALearnedBehaviourEvidence()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
    // A small, open experimental shelter: four posts and two broad roof planes.
    // It is a non-colliding inspection fixture, not generated planet culture.
    const FVector Positions[] = {
        {1140, 650, 55}, {1260, 650, 55}, {1140, 750, 55}, {1260, 750, 55},
        {1200, 674, 125}, {1200, 726, 125}};
    for (int32 I = 0; I < 6; ++I)
    {
        UStaticMeshComponent* Part = CreateDefaultSubobject<UStaticMeshComponent>(*FString::Printf(TEXT("FixturePart%d"), I));
        Part->SetupAttachment(RootComponent);
        if (Cube.Succeeded()) Part->SetStaticMesh(Cube.Object);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetRelativeLocation(Positions[I]);
        Part->SetRelativeScale3D(I < 4 ? FVector(.08, .08, 1.1) : FVector(1.4, .65, .06));
        if (I >= 4) Part->SetRelativeRotation(FRotator(0, 0, I == 4 ? 30 : -30));
        Part->SetVisibility(false);
        FixtureParts.Add(Part);
    }
    FixtureLabel = CreateDefaultSubobject<UTextRenderComponent>(TEXT("FixtureLabel"));
    FixtureLabel->SetupAttachment(RootComponent);
    FixtureLabel->SetRelativeLocation(FVector(1200, 700, 205));
    FixtureLabel->SetWorldSize(18.f);
    FixtureLabel->SetTextRenderColor(FColor::White);
    FixtureLabel->SetVisibility(false);
}

ALearnedBehaviourEvidence* ALearnedBehaviourEvidence::Find(const UWorld* World)
{
    if (!World) return nullptr;
    TActorIterator<ALearnedBehaviourEvidence> It(const_cast<UWorld*>(World));
    return It ? *It : nullptr;
}

void ALearnedBehaviourEvidence::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(ALearnedBehaviourEvidence, SerializedEvidence);
    DOREPLIFETIME(ALearnedBehaviourEvidence, bControlled);
}

void ALearnedBehaviourEvidence::BeginPlay()
{
    Super::BeginPlay();
    if (!HasAuthority()) return;
    bControlled = FParse::Param(FCommandLine::Get(), TEXT("LearnedBehaviourControlled"));
    // Persistence is opt-in, like Planet's session persistence. Seed and map
    // separate independent simulations. A damaged file is never overwritten.
    if (FParse::Param(FCommandLine::Get(), TEXT("PlanetPersist")))
    {
        int32 Seed = 73;
        FParse::Value(FCommandLine::Get(), TEXT("PlanetSeed="), Seed);
        const FString Map = FPaths::MakeValidFileName(GetWorld()->GetMapName());
        SavePath = FPaths::ProjectSavedDir() / FString::Printf(TEXT("LearnedBehaviour-v1-%s-%d-%s.txt"), *Map, Seed, bControlled ? TEXT("controlled") : TEXT("world"));
        if (IFileManager::Get().FileExists(*SavePath))
        {
            FString Data;
            if (IFileManager::Get().FileSize(*SavePath) > MaxEvidenceBytes ||
                !FFileHelper::LoadFileToString(Data, *SavePath) || Data.Len() > MaxEvidenceBytes ||
                !Ledger.load(TCHAR_TO_UTF8(*Data)) || Ledger.history().size() > MaxEvidenceEvents)
            {
                UE_LOG(LogTemp, Error, TEXT("Learned behaviour: cannot load evidence at %s; refusing writes"), *SavePath);
                return;
            }
        }
    }
    if (bControlled)
    {
        Experiment = MakeUnique<learnedbehaviour::ControlledBehaviour>();
        if (!Experiment->restore(Ledger))
        {
            UE_LOG(LogTemp, Error, TEXT("Learned behaviour: incompatible controlled experiment history; refusing writes"));
            Experiment.Reset();
            return;
        }
    }
    SerializedEvidence = UTF8_TO_TCHAR(Ledger.save().c_str());
    bReady = true;
    RefreshFixture();
    ForceNetUpdate();
}

bool ALearnedBehaviourEvidence::Persist(const FString& Data) const
{
    if (SavePath.IsEmpty()) return true;
    const FString Temp = SavePath + TEXT(".tmp");
    if (FFileHelper::SaveStringToFile(Data, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) && IFileManager::Get().Move(*SavePath, *Temp)) return true;
    UE_LOG(LogTemp, Error, TEXT("Learned behaviour: cannot save evidence to %s"), *SavePath);
    return false;
}

bool ALearnedBehaviourEvidence::RecordObserved(const populationmotion::Ledger& Motion, const learnedbehaviour::Event& Event)
{
    // Bound the replicated snapshot; leave headroom for the complete history.
    if (!HasAuthority() || !bReady || Ledger.history().size() >= MaxEvidenceEvents) return false;
    auto Next = Ledger;
    if (!learnedbehaviour::recordObserved(Next, Motion, Event)) return false;
    const FString Data = UTF8_TO_TCHAR(Next.save().c_str());
    if (Data.Len() > MaxEvidenceBytes || !Persist(Data)) return false;
    Ledger = MoveTemp(Next);
    SerializedEvidence = Data;
    RefreshFixture();
    ForceNetUpdate();
    return true;
}

void ALearnedBehaviourEvidence::OnRep_Evidence()
{
    learnedbehaviour::Ledger Next;
    if (SerializedEvidence.Len() > MaxEvidenceBytes || !Next.load(TCHAR_TO_UTF8(*SerializedEvidence)) ||
        Next.history().size() > MaxEvidenceEvents)
    {
        bReady = false;
        RefreshFixture();
        UE_LOG(LogTemp, Error, TEXT("Learned behaviour: rejected invalid replicated evidence"));
        return;
    }
    Ledger = MoveTemp(Next);
    bReady = true;
    RefreshFixture();
}

void ALearnedBehaviourEvidence::RefreshFixture()
{
    const auto* Object = bReady && bControlled ? Ledger.object(learnedbehaviour::ControlledBehaviour::ObjectId) : nullptr;
    for (UStaticMeshComponent* Part : FixtureParts)
        if (Part) Part->SetVisibility(Object && Object->present);
    if (!FixtureLabel) return;
    FixtureLabel->SetVisibility(Object != nullptr);
    if (!Object) return;
    uint64 LearnedAt = 0;
    for (const auto& Event : Ledger.history())
        if (Event.population == Object->population && Event.individual == Object->builder &&
            Event.kind == learnedbehaviour::Kind::Learned)
        {
            LearnedAt = Event.tick;
            break;
        }
    const FString Status = Object->present ? TEXT("SHELTER PRESENT") : TEXT("SHELTER LOST");
    const FString Text = FString::Printf(TEXT("CONTROLLED EXPERIMENT\n%s\nLEARNED %llu  BUILT %llu"),
        *Status, static_cast<unsigned long long>(LearnedAt), static_cast<unsigned long long>(Object->builtAt));
    const FString Complete = Object->present ? Text : Text + FString::Printf(TEXT("\nLOST %llu"), static_cast<unsigned long long>(Object->lostAt));
    FixtureLabel->SetText(FText::FromString(Complete));
}

void ALearnedBehaviourEvidence::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!HasAuthority() || !bReady || !Experiment || Experiment->built) return;
    ExperimentElapsed += DeltaSeconds;
    if (ExperimentElapsed < 1.f) return;
    ExperimentElapsed = 0;
    // The only built-in producer is an explicitly requested controlled fixture.
    // Actual planet aggregate knowledge never becomes an observation here.
    Experiment->step(Ledger, [this](const populationmotion::Ledger& Motion, const learnedbehaviour::Event& Event) {
        return RecordObserved(Motion, Event);
    });
}

bool ALearnedBehaviourEvidence::DestroyControlledShelter()
{
    if (!HasAuthority() || !bReady || !bControlled || !Experiment) return false;
    return Experiment->destroy(Ledger, [this](const populationmotion::Ledger& Motion, const learnedbehaviour::Event& Event) {
        return RecordObserved(Motion, Event);
    });
}

namespace
{
FAutoConsoleCommandWithWorldAndArgs GLearnedBehaviourLoseFixture(
    TEXT("LearnedBehaviour.LoseControlledShelter"),
    TEXT("Authority only: record loss of the opt-in controlled experiment's shelter."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
        if (!Args.IsEmpty())
        {
            UE_LOG(LogTemp, Warning, TEXT("Learned behaviour: loss rejected; command accepts no arguments"));
            return;
        }
        ALearnedBehaviourEvidence* Evidence = ALearnedBehaviourEvidence::Find(World);
        if (!Evidence || !Evidence->HasAuthority())
        {
            UE_LOG(LogTemp, Warning, TEXT("Learned behaviour: loss rejected; run on the authority with the feature enabled"));
            return;
        }
        if (!Evidence->IsControlledExperiment() || !Evidence->IsReady())
        {
            UE_LOG(LogTemp, Warning, TEXT("Learned behaviour: loss rejected; controlled experiment is disabled or unavailable"));
            return;
        }
        if (!Evidence->DestroyControlledShelter())
        {
            UE_LOG(LogTemp, Warning, TEXT("Learned behaviour: loss rejected; shelter is absent or journal commit failed"));
            return;
        }
        UE_LOG(LogTemp, Display, TEXT("Learned behaviour: controlled shelter loss recorded"));
    }));
}
