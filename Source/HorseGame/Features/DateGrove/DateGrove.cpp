#include "Features/DateGrove/DateGrove.h"

#include "Features/DateGrove/GroveRoute.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/BoxComponent.h"
#include "Components/SceneComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/DateGrove/Palms.h"
#include "Features/RideNaqeeb/RideNaqeeb.h"
#include "Foundation/LowPolyMesh.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "ProceduralMeshComponent.h"

namespace
{
constexpr float SignHeight = 275;
constexpr float SignRange = 900; // from the tray to the rider's own horse
constexpr double SaySeconds = 2.5;

const FName DateGroveSlice(TEXT("DateGrove"));

bool DateGroveEnabledOn(const UWorld& World)
{
    const FString Map = UWorld::RemovePIEPrefix(World.GetMapName());
    if (Map == TEXT("PineTrail"))
        return true;
    FString Features;
    FParse::Value(FCommandLine::Get(), TEXT("PastureFeatures="), Features, false);
    return Map == TEXT("Entry") && UPastureFeature::IsListed(Features, TEXT("DateGrove"));
}
} // namespace

ADateGrove::ADateGrove()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Ground")));
    // Every peer has the same simple collision, including a server without visuals.
    auto Block = [this](FName Name, const FVector& Middle, const FVector& Extent) {
        auto* Box = CreateDefaultSubobject<UBoxComponent>(Name);
        Box->SetupAttachment(RootComponent);
        Box->SetRelativeLocation(Middle);
        Box->InitBoxExtent(Extent);
        Box->SetCollisionProfileName(TEXT("BlockAll"));
        Box->SetGenerateOverlapEvents(false);
    };
    Block(TEXT("Stand"), FVector(0, 0, dategrove::kTrayHeight / 2), FVector(30, 30, dategrove::kTrayHeight / 2));
    for (int32 I = 0; I < UE_ARRAY_COUNT(dategrove::kPalms); ++I)
    {
        const dategrove::Palm& Palm = dategrove::kPalms[I];
        // The trunk leans little below a horse's back.
        Block(*FString::Printf(TEXT("Trunk%d"), I), LowPolyMesh::ToUnreal(Palm.foot) + FVector(0, 0, 150),
              FVector(dategrove::kTrunkRadius, dategrove::kTrunkRadius, 150));
    }
}

void ADateGrove::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(ADateGrove, Bunches);
}

TOptional<FVector> ADateGrove::Spot(const FString& MapName)
{
    const FString Map = UWorld::RemovePIEPrefix(MapName);
    // To the riders' left, outside the lanes that the arena's probes gallop along.
    if (Map == TEXT("Entry"))
        return FVector(600, -3200, 0);
    // Pine Valley's clearing at the far end of the trail.
    if (Map == TEXT("PineTrail"))
        return FVector(dategrove::kGroveInValley[0], dategrove::kGroveInValley[1], 0);
    return {};
}

ADateGrove* ADateGrove::Find(const UWorld* World)
{
    if (!World)
        return nullptr;
    TActorIterator<ADateGrove> It(const_cast<UWorld*>(World));
    return It ? *It : nullptr;
}

void ADateGrove::BeginPlay()
{
    Super::BeginPlay();
    if (GetNetMode() != NM_DedicatedServer)
        Build();
    UE_LOG(LogTemp, Display, TEXT("DateGrove ready with %d bunches"), GetBunches());
}

void ADateGrove::Build()
{
    Shapes = NewObject<UProceduralMeshComponent>(this);
    Shapes->SetupAttachment(RootComponent);
    Shapes->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Shapes->RegisterComponent();
    UMaterialInterface* Paint = LowPolyMesh::Paint();
    LowPolyMesh::AddSection(*Shapes, 0, dategrove::scenery(), Paint);
    for (int32 I = 0; I < dategrove::kFullTray; ++I)
        LowPolyMesh::AddSection(*Shapes, I + 1, dategrove::bunch(I), Paint);
    OnRep_Bunches();

    auto Letters = [this](USceneComponent* Parent, const FVector& At, const FColor& Colour) {
        auto* Text = NewObject<UTextRenderComponent>(this);
        Text->SetupAttachment(Parent);
        Text->SetRelativeLocation(At);
        Text->SetHorizontalAlignment(EHTA_Center);
        Text->SetVerticalAlignment(EVRTA_TextBottom);
        Text->SetWorldSize(24);
        LowPolyMesh::SetCaptionMaterial(*Text);
        Text->SetTextRenderColor(Colour);
        Text->SetCastShadow(false);
        Text->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Text->SetVisibility(false);
        Text->RegisterComponent();
        return Text;
    };
    Sign = Letters(RootComponent, FVector(0, 0, SignHeight), FColor(255, 214, 140));
    // A dark copy just behind keeps the letters readable against the sky and the snow.
    SignShade = Letters(Sign, FVector(-1.5, 1.2, -1.2), FColor(24, 16, 14));
}

void ADateGrove::OnRep_Bunches()
{
    if (Shapes)
        for (int32 I = 0; I < dategrove::kFullTray; ++I)
            Shapes->SetMeshSectionVisible(I + 1, I < Bunches);
}

bool ADateGrove::TakeBunch()
{
    if (!HasAuthority() || !Tray.take())
        return false;
    Bunches = Tray.bunches;
    OnRep_Bunches();
    ForceNetUpdate();
    return true;
}

void ADateGrove::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (HasAuthority())
    {
        Tray.grow(DeltaSeconds);
        if (Bunches != Tray.bunches)
        {
            Bunches = Tray.bunches;
            OnRep_Bunches();
        }
    }
    if (Sign)
        UpdateSign();
}

void ADateGrove::Say(const FString& Line)
{
    Said = Line;
    SaidUntil = GetWorld()->GetTimeSeconds() + SaySeconds;
}

void ADateGrove::UpdateSign()
{
    const auto* Viewer = GetWorld()->GetFirstPlayerController();
    const APawn* Pawn = Viewer ? Viewer->GetPawn().Get() : nullptr;
    const auto* Eater = Pawn ? Pawn->FindComponentByClass<UDateEater>() : nullptr;
    FString Line;
    if (Eater && Viewer->PlayerCameraManager && FVector::DistSquared2D(Pawn->GetActorLocation(), GetActorLocation()) < FMath::Square(SignRange))
    {
        const char* Why = Eater->Refusal();
        if (GetWorld()->GetTimeSeconds() < SaidUntil)
            Line = Said;
        else if (!Why)
            Line = TEXT("T: eat a date");
        else if (Why == dategrove::kTooFar)
            Line = TEXT("Walk up to the dates");
        else if (Bunches == 0)
            Line = UTF8_TO_TCHAR(Why);
    }
    if (SignText != Line)
    {
        SignText = Line;
        for (UTextRenderComponent* Text : {Sign.Get(), SignShade.Get()})
        {
            Text->SetText(FText::FromString(Line));
            Text->SetVisibility(!Line.IsEmpty());
        }
    }
    if (Line.IsEmpty())
        return;
    // Text faces its +X axis. Keep it upright and turned toward the camera.
    FRotator Face = (Viewer->PlayerCameraManager->GetCameraLocation() - Sign->GetComponentLocation()).Rotation();
    Face.Pitch = 0;
    Face.Roll = 0;
    Sign->SetWorldRotation(Face);
}

UDateEater::UDateEater()
{
    PrimaryComponentTick.bCanEverTick = true;
}

void UDateEater::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UDateEater, EatenAt);
}

double UDateEater::ServerNow() const
{
    const auto* State = GetWorld()->GetGameState();
    return State ? State->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds();
}

bool UDateEater::IsLeaving() const
{
    const auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    return Horse->GetCharacterMovement()->IsFalling() || Horse->GetVelocity().Size2D() > dategrove::kLeavingSpeed;
}

const char* UDateEater::Refusal(double Slack) const
{
    const auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    const auto* Grove = ADateGrove::Find(GetWorld());
    dategrove::Ask Ask;
    const FVector Muzzle = Horse->GetActorLocation() + Horse->GetActorForwardVector() * dategrove::kMuzzleAhead;
    Ask.muzzleToTray = Grove ? FVector::Dist2D(Muzzle, Grove->GetActorLocation()) - Slack * dategrove::kSlackReach : UE_BIG_NUMBER;
    Ask.speed = Horse->GetVelocity().Size2D() - Slack * dategrove::kSlackSpeed;
    Ask.grounded = !Horse->GetCharacterMovement()->IsFalling();
    Ask.busy = dategrove::momentAt(ServerNow(), Predicted >= 0 ? Predicted : EatenAt).busy;
    Ask.bunches = Grove ? Grove->GetBunches() : 0;
    return dategrove::refusal(Ask);
}

void UDateEater::PressEat()
{
    if (const char* Why = Refusal())
    {
        Refuse(UTF8_TO_TCHAR(Why));
        return;
    }
    if (!GetOwner()->HasAuthority())
        Predicted = ServerNow();
    ServerEat();
}

void UDateEater::ServerEat_Implementation()
{
    const char* Why = Refusal(1);
    auto* Grove = ADateGrove::Find(GetWorld());
    if (!Why && Grove && Grove->TakeBunch())
    {
        EatenAt = ServerNow();
        GetOwner()->ForceNetUpdate();
        UE_LOG(LogTemp, Display, TEXT("DateGrove %s ate a date, %d bunches left"), *GetOwner()->GetName(), Grove->GetBunches());
        return;
    }
    const FString Reason = Why ? UTF8_TO_TCHAR(Why) : TEXT("The tray is empty");
    UE_LOG(LogTemp, Display, TEXT("DateGrove refused %s: %s"), *GetOwner()->GetName(), *Reason);
    ClientRefused(Reason);
}

void UDateEater::ClientRefused_Implementation(const FString& Reason)
{
    bServerRefused = true;
    Predicted = -1; // the head comes back up
    Refuse(Reason);
}

void UDateEater::Refuse(const FString& Reason)
{
    LastRefusal = Reason;
    if (auto* Grove = ADateGrove::Find(GetWorld()))
        Grove->Say(Reason);
}

void UDateEater::OnRep_EatenAt()
{
    if (EatenAt >= 0)
        Predicted = -1;
}

void UDateEater::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    if (Horse->IsLocallyControlled())
        if (auto* PC = Cast<APlayerController>(Horse->GetController());
            PC && !PC->bShowMouseCursor && PC->WasInputKeyJustPressed(EKeys::T))
            PressEat();
    if (Horse->HasAuthority() && EatenAt >= 0 && (IsLeaving() || ServerNow() >= dategrove::danceEnd(EatenAt)))
    {
        EatenAt = -1;
        Horse->ForceNetUpdate();
    }
    if (GetNetMode() != NM_DedicatedServer)
        Perform(Delta);
}

void UDateEater::Perform(float Delta)
{
    if (!Naqeeb)
    {
        // RideNaqeeb registers its mesh when the horse is ready. Without it nobody dances.
        Naqeeb = GetOwner()->FindComponentByClass<UNaqeebMesh>();
        if (!Naqeeb)
            return;
        Naqeeb->AddTickPrerequisiteComponent(this);
    }
    // The wardrobe can swap the horse for its classic model at any time.
    if (Model != Naqeeb->GetSkeletalMeshAsset())
    {
        Model = Naqeeb->GetSkeletalMeshAsset();
        if (Model && !Dancer.setup(UNaqeebMesh::RestJoints(*Model)))
            UE_LOG(LogTemp, Error, TEXT("DateGrove cannot find Naqeeb's joints, so the dance is off"));
    }

    const double Now = ServerNow();
    // A bite that the server accepted and ended before the rider heard of it never replicates.
    if (Predicted >= 0 && Now > Predicted + 2)
        Predicted = -1;
    const double Wanted = Predicted >= 0 ? Predicted : EatenAt;
    if (Wanted >= 0 && Wanted != Shown)
    {
        Shown = Wanted;
        Presence = 1;
    }
    const bool bStay = Wanted >= 0 && !IsLeaving();
    Presence = FMath::FInterpConstantTo(Presence, bStay ? 1.f : 0.f, Delta, 4.f);
    if (Presence <= 0 && Wanted < 0)
        Shown = -1;

    const dategrove::Moment Moment = dategrove::momentAt(Now, Shown);
    if (!Moment.busy || Presence <= 0)
    {
        Naqeeb->SetTurns(DateGroveSlice, {});
        return;
    }
    dategrove::Vec Rim;
    if (const auto* Grove = ADateGrove::Find(GetWorld()))
    {
        // The model faces -X, so the actor's frame turns half way round.
        const FVector Middle = GetOwner()->GetActorTransform().InverseTransformPositionNoScale(Grove->GetActorLocation());
        Rim = dategrove::nearRim({-Middle.X, -Middle.Y, 0});
    }
    Naqeeb->SetTurns(DateGroveSlice, Dancer.pose(Moment.beat, Moment.dance * Presence, Moment.bite * Presence, Rim));
}

void UDateGroveFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_Client || !DateGroveEnabledOn(World))
        return;
    if (const TOptional<FVector> Spot = ADateGrove::Spot(World.GetMapName()))
        World.SpawnActor<ADateGrove>(ADateGrove::StaticClass(), FTransform(*Spot));
}

void UDateGroveFeature::HorseReady(AHorseRunner& Horse)
{
    if (DateGroveEnabledOn(*Horse.GetWorld()))
        AddReplicatedComponent<UDateEater>(Horse);
}
