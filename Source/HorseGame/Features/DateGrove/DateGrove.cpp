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
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInterface.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "ProceduralMeshComponent.h"

namespace
{
constexpr float SignHeight = 275;
constexpr float SignRange = 900; // from the tray to the rider's own horse
constexpr double SaySeconds = 2.5;

FVector ToUnreal(const dategrove::Vec& V)
{
    return FVector(V.x, V.y, V.z);
}

void AddSection(UProceduralMeshComponent& Mesh, int32 Section, const dategrove::Shape& Shape, UMaterialInterface* Paint)
{
    TArray<FVector> Vertices, Normals;
    TArray<int32> Triangles;
    TArray<FColor> Colours;
    for (const dategrove::Corner& Corner : Shape)
    {
        Triangles.Add(Vertices.Num());
        Vertices.Add(ToUnreal(Corner.at));
        Normals.Add(ToUnreal(Corner.normal));
        Colours.Add(FColor(Corner.colour.r, Corner.colour.g, Corner.colour.b, 0)); // alpha 0: nothing glows
    }
    Mesh.CreateMeshSection(Section, Vertices, Triangles, Normals, TArray<FVector2D>(), Colours, TArray<FProcMeshTangent>(), false);
    if (Paint)
        Mesh.SetMaterial(Section, Paint);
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
        Block(*FString::Printf(TEXT("Trunk%d"), I), ToUnreal(Palm.foot) + FVector(0, 0, 150),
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
    // Pine Valley's matte vertex-colour material, with an engine fallback for stripped builds.
    UMaterialInterface* Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Features/PineValley/Paint.Paint"));
    if (!Paint)
        Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"));
    AddSection(*Shapes, 0, dategrove::scenery(), Paint);
    for (int32 I = 0; I < dategrove::kFullTray; ++I)
        AddSection(*Shapes, I + 1, dategrove::bunch(I), Paint);
    OnRep_Bunches();

    Sign = NewObject<UTextRenderComponent>(this);
    Sign->SetupAttachment(RootComponent);
    Sign->SetRelativeLocation(FVector(0, 0, SignHeight));
    Sign->SetHorizontalAlignment(EHTA_Center);
    Sign->SetVerticalAlignment(EVRTA_TextBottom);
    Sign->SetWorldSize(24);
    Sign->SetTextRenderColor(FColor(255, 214, 140));
    Sign->SetCastShadow(false);
    Sign->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Sign->SetVisibility(false);
    Sign->RegisterComponent();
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
        Sign->SetText(FText::FromString(Line));
        Sign->SetVisibility(!Line.IsEmpty());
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

std::vector<dategrove::Joint> UDateEater::RestPose(const USkeletalMesh& Model)
{
    const FReferenceSkeleton& Skeleton = Model.GetRefSkeleton();
    std::vector<dategrove::Joint> Joints;
    TArray<FTransform> Placed;
    for (int32 I = 0; I < Skeleton.GetNum(); ++I)
    {
        const int32 Parent = Skeleton.GetParentIndex(I);
        const FTransform& Local = Skeleton.GetRefBonePose()[I];
        const FTransform At = Parent == INDEX_NONE ? Local : Local * Placed[Parent];
        Placed.Add(At);
        const FVector Where = At.GetLocation();
        Joints.push_back({TCHAR_TO_UTF8(*Skeleton.GetBoneName(I).ToString()), Parent, {Where.X, Where.Y, Where.Z}});
    }
    return Joints;
}

void UDateEater::Perform(float Delta)
{
    if (!Naqeeb)
    {
        // RideNaqeeb registers its mesh when the horse is ready. Without it nobody dances.
        Naqeeb = GetOwner()->FindComponentByClass<UNaqeebMesh>();
        if (!Naqeeb || !Naqeeb->GetSkeletalMeshAsset())
        {
            Naqeeb = nullptr;
            return;
        }
        Naqeeb->AddTickPrerequisiteComponent(this);
        if (!Dancer.setup(RestPose(*Naqeeb->GetSkeletalMeshAsset())))
            UE_LOG(LogTemp, Error, TEXT("DateGrove cannot find Naqeeb's joints, so the dance is off"));
        for (const dategrove::Joint& Joint : Dancer.rest())
            BoneNames.Add(UTF8_TO_TCHAR(Joint.name.c_str()));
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

    Naqeeb->Turns.Reset();
    const dategrove::Moment Moment = dategrove::momentAt(Now, Shown);
    if (!Moment.busy || Presence <= 0)
        return;
    dategrove::Vec Rim;
    if (const auto* Grove = ADateGrove::Find(GetWorld()))
    {
        // The model faces -X, so the actor's frame turns half way round.
        const FVector Middle = GetOwner()->GetActorTransform().InverseTransformPositionNoScale(Grove->GetActorLocation());
        Rim = dategrove::nearRim({-Middle.X, -Middle.Y, 0});
    }
    for (const dategrove::BoneTurn& Turn : Dancer.pose(Moment.beat, Moment.dance * Presence, Moment.bite * Presence, Rim))
        Naqeeb->Turns.Add({BoneNames[Turn.joint], FQuat(Turn.turn.x, Turn.turn.y, Turn.turn.z, Turn.turn.w), ToUnreal(Turn.shift)});
}

void UDateGroveFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_Client)
        return;
    if (const TOptional<FVector> Spot = ADateGrove::Spot(World.GetMapName()))
        World.SpawnActor<ADateGrove>(ADateGrove::StaticClass(), FTransform(*Spot));
}

void UDateGroveFeature::HorseReady(AHorseRunner& Horse)
{
    AddReplicatedComponent<UDateEater>(Horse);
}
