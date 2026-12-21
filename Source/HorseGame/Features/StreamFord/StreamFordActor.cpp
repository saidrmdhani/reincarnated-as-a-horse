#include "Features/StreamFord/StreamFordActor.h"

#include "Components/CapsuleComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "EngineUtils.h"
#include "Features/PlanetGround/PlanetGroundActor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "ProceduralMeshComponent.h"

StreamFordArt::FRequest StreamFordArt::FromCommandLine(const TCHAR* CommandLine)
{
    FRequest Out;
    FParse::Value(CommandLine, TEXT("StreamSeed="), Out.Seed);
    FParse::Value(CommandLine, TEXT("StreamFordShift="), Out.FordShift);
    FParse::Value(CommandLine, TEXT("StreamFlood="), Out.Flood);
    Out.bClosed = FParse::Param(CommandLine, TEXT("StreamClosed"));
    Out.FordShift = FMath::Clamp(Out.FordShift, -400.f, 400.f);
    Out.Flood = FMath::Clamp(Out.Flood, 0.f, float(stream::kFloodMax));
    return Out;
}

stream::Design StreamFordArt::DesignFor(const genfield::Field& Field, const FRequest& Request, const stream::Drainage* Planet)
{
    const uint64 Seed = Request.Seed ? uint64(Request.Seed) : Field.seed;
    stream::Design D = Planet && Planet->ok() ? stream::along(Field.layout, Planet->dirX, Planet->dirY, Seed)
                                              : stream::along(Field.layout, 1, 0, Seed);
    D.fordDistance += Request.FordShift;
    D.fordClosed = Request.bClosed;
    D.flood = Request.Flood;
    return D;
}

void StreamFordArt::ToSection(const std::vector<stream::WaterVertex>& Sheet, TArray<FVector>& Vertices, TArray<int32>& Triangles,
                              TArray<FVector>& Normals, TArray<FColor>& Colours)
{
    Vertices.Reset(int32(Sheet.size()));
    Triangles.Reset(int32(Sheet.size()));
    Normals.Init(FVector::UpVector, int32(Sheet.size()));
    Colours.Reset(int32(Sheet.size()));
    for (const stream::WaterVertex& W : Sheet)
    {
        Triangles.Add(Vertices.Num());
        Vertices.Add(FVector(W.x, W.y, W.z));
        const double Deep = FMath::Clamp(W.depth / 50.0, 0.0, 1.0);
        Colours.Add(FColor(uint8(90 - 50 * Deep), uint8(160 - 60 * Deep), uint8(185 - 40 * Deep), uint8(FMath::Clamp(W.foam, 0.0, 1.0) * 255)));
    }
}

// ---------------------------------------------------------------------------------------------

AStreamFordDefinition::AStreamFordDefinition()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = false;
}

void AStreamFordDefinition::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(AStreamFordDefinition, Seed, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AStreamFordDefinition, FordShift, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AStreamFordDefinition, bClosed, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AStreamFordDefinition, Flood, COND_InitialOnly);
    DOREPLIFETIME(AStreamFordDefinition, ServerDigest);
}

void AStreamFordDefinition::Configure(const StreamFordArt::FRequest& Request)
{
    Seed = Request.Seed;
    FordShift = Request.FordShift;
    bClosed = Request.bClosed;
    Flood = Request.Flood;
}

void AStreamFordDefinition::BeginPlay()
{
    Super::BeginPlay();
    Hand(); // The server, and a client whose initial properties arrived before BeginPlay.
}

void AStreamFordDefinition::OnRep_Request()
{
    if (HasActorBegunPlay())
        Hand();
}

void AStreamFordDefinition::OnRep_Digest()
{
    if (UStreamFordFeature* Feature = GetWorld() ? GetWorld()->GetSubsystem<UStreamFordFeature>() : nullptr)
        Feature->ServerDigestArrived(ServerDigest);
}

void AStreamFordDefinition::Hand()
{
    UStreamFordFeature* Feature = GetWorld() ? GetWorld()->GetSubsystem<UStreamFordFeature>() : nullptr;
    if (!Feature)
    {
        UE_LOG(LogTemp, Warning, TEXT("StreamFord definition arrived, but this peer lacks -PastureFeatures=StreamFord"));
        return;
    }
    StreamFordArt::FRequest Request;
    Request.Seed = Seed, Request.FordShift = FordShift, Request.bClosed = bClosed, Request.Flood = Flood;
    Feature->SetRequest(Request);
    if (ServerDigest != 0)
        Feature->ServerDigestArrived(ServerDigest);
}

// ---------------------------------------------------------------------------------------------

AStreamWater::AStreamWater()
{
    PrimaryActorTick.bCanEverTick = true;
    Water = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Water"));
    Water->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Water->SetCastShadow(false);
    RootComponent = Water;
    Rings = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Rings"));
    Rings->SetupAttachment(Water);
    Rings->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Rings->SetCastShadow(false);
}

void AStreamWater::Clear()
{
    SetActorTickEnabled(false);
    BuiltGround.reset();
    Water->ClearAllMeshSections();
    Rings->ClearInstances();
    Live.Reset();
    NextRing = 0;
    Beat.Reset();
}

void AStreamWater::Build(std::shared_ptr<const stream::Ground> Ground, const genfield::Field& Field)
{
    Clear();
    BuiltGround = MoveTemp(Ground);
    SetActorTickEnabled(true);
    UMaterialInterface* Surface = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Features/PineValley/Stream.Stream"));
    if (Surface)
    {
        auto* Flow = UMaterialInstanceDynamic::Create(Surface, Water);
        Flow->SetVectorParameterValue(TEXT("RegionalFlow"),
            FLinearColor(BuiltGround->downX(), BuiltGround->downY(), 1, 0));
        Surface = Flow;
    }
    else
        Surface = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"));
    int32 Section = 0, Triangles = 0;
    for (int32 J = 0; J < Field.layout.patchesY; ++J)
        for (int32 I = 0; I < Field.layout.patchesX; ++I)
        {
            const std::vector<stream::WaterVertex> Sheet = stream::waterSheet(*BuiltGround, genfield::patchRegion(Field, I, J));
            if (Sheet.empty())
                continue;
            TArray<FVector> Vertices, Normals;
            TArray<int32> Indices;
            TArray<FColor> Colours;
            StreamFordArt::ToSection(Sheet, Vertices, Indices, Normals, Colours);
            Water->CreateMeshSection(Section, Vertices, Indices, Normals, TArray<FVector2D>(), Colours, TArray<FProcMeshTangent>(), false);
            if (Surface)
                Water->SetMaterial(Section, Surface);
            Triangles += Indices.Num() / 3;
            ++Section;
        }
    if (UStaticMesh* Ring = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Features/PineValley/Ring.Ring")))
    {
        Rings->SetStaticMesh(Ring);
        for (int32 K = Rings->GetInstanceCount(); K < 24; ++K)
            Rings->AddInstance(FTransform(FQuat::Identity, FVector(0, 0, -10000), FVector::ZeroVector));
    }
    UE_LOG(LogTemp, Display, TEXT("StreamFord water: %d sections, %d triangles"), Section, Triangles);
}

bool AStreamWater::HasContinuousWaterAt(double Y) const
{
    FLinearColor Flow;
    const UMaterialInterface* Surface = Water->GetMaterial(0);
    if (!BuiltGround || !Surface || !Surface->GetVectorParameterValue(FMaterialParameterInfo(TEXT("RegionalFlow")), Flow)
        || !FMath::IsNearlyEqual(Flow.R, float(BuiltGround->downX()))
        || !FMath::IsNearlyEqual(Flow.G, float(BuiltGround->downY())) || Flow.B < 0.99f)
        return false;
    const auto SameVertex = [](const FProcMeshVertex& A, const FProcMeshVertex& B) {
        return A.Position.Equals(B.Position, 0.01) && A.Color == B.Color;
    };
    TMap<int64, FProcMeshVertex> Banks[2];
    for (int32 Index = 0; Index < Water->GetNumSections(); ++Index)
    {
        const FProcMeshSection* Section = Water->GetProcMeshSection(Index);
        const int32 Side = Section->SectionLocalBox.GetCenter().Y < Y ? 0 : 1;
        for (const FProcMeshVertex& Vertex : Section->ProcVertexBuffer)
            if (FMath::IsNearlyEqual(Vertex.Position.Y, Y, 0.01) &&
                BuiltGround->water(Vertex.Position.X, Y).depth > 0.5)
            {
                const int64 X = FMath::RoundToInt64(Vertex.Position.X * 100);
                if (const FProcMeshVertex* Existing = Banks[Side].Find(X); Existing && !SameVertex(*Existing, Vertex))
                    return false;
                Banks[Side].Add(X, Vertex);
            }
    }
    if (Banks[0].Num() < 2 || Banks[0].Num() != Banks[1].Num())
        return false;
    for (const auto& Entry : Banks[0])
    {
        const FProcMeshVertex* Other = Banks[1].Find(Entry.Key);
        if (!Other || !SameVertex(Entry.Value, *Other))
            return false;
    }
    return true;
}

int32 AStreamWater::ImpactCount(const AActor& Horse) const
{
    const FRiderImpact* Impact = Beat.Find(&Horse);
    return Impact ? Impact->Count : 0;
}

void AStreamWater::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!BuiltGround || !Rings->GetStaticMesh())
        return;
    for (auto It = Beat.CreateIterator(); It; ++It)
        if (!It.Key().IsValid())
            It.RemoveCurrent();
    // First contact and then about three hoof impacts per second at a trot.
    const genfield::Layout& L = BuiltGround->layout();
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
    {
        const FVector At = It->GetActorLocation();
        if (At.X < L.originX || At.X > L.originX + genfield::detail::width(L) ||
            At.Y < L.originY || At.Y > L.originY + genfield::detail::depth(L))
            continue;
        const stream::Water W = BuiltGround->water(At.X, At.Y);
        FRiderImpact& Impact = Beat.FindOrAdd(*It);
        const double Foot = At.Z - It->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        if (!W.wet || Foot > W.level || !It->GetCharacterMovement()->IsMovingOnGround() || It->GetVelocity().Size2D() < 40)
        {
            Impact.bWading = false;
            continue;
        }
        Impact.Time += DeltaSeconds;
        if (Impact.bWading && Impact.Time < 0.33f)
            continue;
        Impact.bWading = true;
        Impact.Time = 0;
        ++Impact.Count;
        const FRing Ring{FVector(At.X, At.Y, W.level + 1),
                         FVector(W.currentX, W.currentY, 0) * W.speed};
        if (Live.Num() < 24)
            Live.Add(Ring);
        else
        {
            Live[NextRing] = Ring;
            NextRing = (NextRing + 1) % 24;
        }
    }
    // Nothing to move while no ring is showing and none were showing last frame.
    if (Live.IsEmpty())
        return;
    bool bAnyAlive = false;
    for (int32 K = 0; K < 24; ++K)
    {
        FTransform T(FQuat::Identity, FVector(0, 0, -10000), FVector::ZeroVector);
        if (K < Live.Num())
        {
            FRing& R = Live[K];
            R.Age += DeltaSeconds;
            const float Life = R.Age / 1.2f;
            if (Life < 1)
            {
                T = FTransform(FQuat::Identity, R.Location + R.Current * R.Age,
                               FVector(0.6f + 1.8f * Life) * (1 - Life * Life));
                bAnyAlive = true;
            }
        }
        Rings->UpdateInstanceTransform(K, T, true, K == 23, true);
    }
    // Once every ring has faded (and been hidden above), stop updating until a hoof splashes again.
    if (!bAnyAlive)
    {
        Live.Reset();
        NextRing = 0;
    }
}

// ---------------------------------------------------------------------------------------------

void UStreamFordFeature::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    // PlanetGround first, so its source is in place for this one to wrap.
    FString List;
    FParse::Value(FCommandLine::Get(), TEXT("PastureFeatures="), List, false);
    if (IsListed(List, TEXT("PlanetGround")))
        Collection.InitializeDependency<UPlanetGroundFeature>();
    if (UGenerationFieldFeature* Field = Collection.InitializeDependency<UGenerationFieldFeature>())
    {
        Previous = Field->GetSource();
        Field->SetSource([this](genfield::Field& Next) { return Fill(Next); });
    }
    else
        UE_LOG(LogTemp, Warning, TEXT("StreamFord needs -PastureFeatures=GenerationField as well"));
}

void UStreamFordFeature::Deinitialize()
{
    if (UGenerationFieldFeature* Field = GetWorld() ? GetWorld()->GetSubsystem<UGenerationFieldFeature>() : nullptr)
        Field->SetSource(Previous);
    Previous = {};
    Super::Deinitialize();
}

void UStreamFordFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    bServer = World.GetNetMode() != NM_Client;
    if (!bServer)
        return;
    FActorSpawnParameters Params;
    Params.bDeferConstruction = true;
    auto* Spawned = World.SpawnActor<AStreamFordDefinition>(AStreamFordDefinition::StaticClass(), FTransform::Identity, Params);
    if (!Spawned)
        return;
    Spawned->Configure(StreamFordArt::FromCommandLine(FCommandLine::Get()));
    Definition = Spawned;
    Spawned->FinishSpawning(FTransform::Identity);
}

void UStreamFordFeature::SetRequest(const StreamFordArt::FRequest& InRequest)
{
    Request = InRequest;
    bHasRequest = true;
    Built.reset();
    BuiltOn = nullptr;
    bApplied = false;
    if (WaterActor)
        WaterActor->Clear();
    // If the field already exists it is waiting for this; otherwise its BeginPlay will ask.
    if (AGenerationField* Field = AGenerationField::Find(GetWorld()))
        Field->Refresh();
}

bool UStreamFordFeature::Fill(genfield::Field& Next)
{
    if (!bHasRequest)
        return false; // Wait for the definition.
    if (Previous && !Previous(Next))
        return false; // Wait for the wrapped source, such as a planet snapshot.
    const TArray<double> Layout = GenerationFieldMesh::PackLayout(Next.layout);
    const FIntPoint Patches(Next.layout.patchesX, Next.layout.patchesY);
    if (Built && BuiltOn == Next.ground.get() && BuiltLayout == Layout && BuiltSeed == Next.seed && BuiltPatches == Patches)
    {
        Next.ground = Built; // The same pointer, so AGenerationField::Refresh does not rebuild for nothing.
        return true;
    }
    // On planet ground, follow the simulation's drainage where the field sits.
    stream::Drainage Planet;
    bool bPlanet = false;
    if (const UPlanetGroundFeature* PlanetFeature = GetWorld() ? GetWorld()->GetSubsystem<UPlanetGroundFeature>() : nullptr;
        PlanetFeature && PlanetFeature->IsReady() && Next.ground)
    {
        const auto& Framed = static_cast<const planetground::ArenaGround&>(*Next.ground);
        const double Cx = Next.layout.originX + Next.layout.patchSize * Next.layout.patchesX / 2;
        const double Cy = Next.layout.originY + Next.layout.patchSize * Next.layout.patchesY / 2;
        Planet = stream::drainage(PlanetFeature->GetSnapshot(), PlanetFeature->GetAnchor().face, Framed.planetX(Cx), Framed.planetY(Cy));
        bPlanet = true;
        if (!Planet.ok())
            UE_LOG(LogTemp, Warning, TEXT("StreamFord: %s. Using the authored direction."), UTF8_TO_TCHAR(Planet.error.c_str()));
    }
    const stream::Design Design = StreamFordArt::DesignFor(Next, Request, bPlanet ? &Planet : nullptr);
    const stream::Built Carved = stream::build(Next, Design);
    if (WaterActor)
        WaterActor->Clear();
    BuiltOn = Next.ground.get();
    BuiltLayout = Layout;
    BuiltSeed = Next.seed;
    BuiltPatches = Patches;
    if (!Carved.ok())
    {
        if (!bRefusedLogged)
            UE_LOG(LogTemp, Error, TEXT("StreamFord refused: %s. The field keeps its ground without a stream."), UTF8_TO_TCHAR(Carved.error.c_str()));
        bRefusedLogged = true;
        Built.reset();
        return true;
    }
    Built = Carved.ground;
    Next.ground = Built;
    bApplied = false;
    if (AGenerationField* Field = AGenerationField::Find(GetWorld()); Field && !bApplyQueued)
    {
        bApplyQueued = true;
        if (Field->IsBuilt())
        {
            // Fill runs inside the field's rebuild, before it drops the old build, so WhenBuilt would
            // fire now against the old ground. Ask again on the next tick, once the rebuild is done.
            TWeakObjectPtr<UStreamFordFeature> WeakThis(this);
            TWeakObjectPtr<AGenerationField> WeakField(Field);
            GetWorld()->GetTimerManager().SetTimerForNextTick([WeakThis, WeakField] {
                if (WeakThis.IsValid() && WeakField.IsValid())
                    WeakField->WhenBuilt([WeakThis](AGenerationField& Done) {
                        if (WeakThis.IsValid())
                            WeakThis->Applied(Done);
                    });
                else if (WeakThis.IsValid())
                    WeakThis->bApplyQueued = false;
            });
        }
        else
            Field->WhenBuilt([this](AGenerationField& Done) { Applied(Done); });
    }
    return true;
}

void UStreamFordFeature::Applied(AGenerationField& Field)
{
    bApplyQueued = false;
    if (!Built || Field.Definition().ground != Built)
        return; // Built without the stream (refused), or replaced since.
    bApplied = true;
    LocalDigest = stream::digest(*Built);
    UE_LOG(LogTemp, Display, TEXT("StreamFord built on %s: ford at (%.0f, %.0f), lowest bed %.1f, digest %016llx"),
           bServer ? TEXT("server") : TEXT("client"), Built->fordX(), Built->fordY(), Built->lowestBed(), LocalDigest);
    if (bServer)
    {
        if (AStreamFordDefinition* Def = Definition.Get())
            Def->SetServerDigest(LocalDigest);
    }
    else
        Compare();
    if (GetWorld()->GetNetMode() != NM_DedicatedServer)
    {
        if (!WaterActor)
            WaterActor = GetWorld()->SpawnActor<AStreamWater>(AStreamWater::StaticClass(), FTransform::Identity);
        if (WaterActor)
            WaterActor->Build(Built, Field.Definition());
    }
}

void UStreamFordFeature::ServerDigestArrived(uint64 Digest)
{
    ServerDigest = Digest;
    Compare();
}

void UStreamFordFeature::Compare()
{
    if (bServer || ServerDigest == 0 || !bApplied)
        return;
    bDesynced = LocalDigest != ServerDigest;
    if (bDesynced)
        UE_LOG(LogTemp, Error, TEXT("StreamFord desync: this client built %016llx, the server %016llx"), LocalDigest, ServerDigest);
}

stream::Water UStreamFordFeature::WaterAt(const FVector& World) const
{
    if (!IsReady())
        return {};
    return Built->water(World.X, World.Y);
}
