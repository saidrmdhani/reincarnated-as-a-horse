#include "Features/GroundStreaming/GroundStreamingActor.h"

#include "Components/BoxComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "ProceduralMeshComponent.h"
#include "Tasks/Task.h"

FGroundStreamingOptions FGroundStreamingOptions::FromCommandLine(const TCHAR* CommandLine)
{
    FGroundStreamingOptions O;
    FParse::Value(CommandLine, TEXT("GroundSeed="), O.Seed);
    FParse::Value(CommandLine, TEXT("GroundDetail="), O.DetailBias);
    FParse::Value(CommandLine, TEXT("GroundApplyPerFrame="), O.ApplyPerFrame);
    FParse::Value(CommandLine, TEXT("GroundSlowLoad="), O.SlowLoad);
    FParse::Value(CommandLine, TEXT("GroundReseedAfter="), O.ReseedAfter);
    FParse::Value(CommandLine, TEXT("GroundApplyBudgetMs="), O.ApplyBudgetMs);
    O.bTestEdit = FParse::Param(CommandLine, TEXT("GroundTestEdit"));
    FParse::Value(CommandLine, TEXT("GroundEditsFile="), O.EditsFile);
    O.bNoSave = FParse::Param(CommandLine, TEXT("GroundNoSave"));
    FParse::Value(CommandLine, TEXT("GroundPoolLimit="), O.PoolLimit);
    O.PoolLimit = FMath::Clamp(O.PoolLimit, 8, 100000);
    O.DetailBias = FMath::Clamp(O.DetailBias, 0, streaming::kMaxLevel);
    O.ApplyPerFrame = FMath::Clamp(O.ApplyPerFrame, 1, 16);
    O.SlowLoad = FMath::Clamp(O.SlowLoad, 0.f, 10.f);
    O.ApplyBudgetMs = FMath::Clamp(O.ApplyBudgetMs, 0.5f, 100.f);
    return O;
}

void GroundStreamingMesh::ToSection(const std::vector<genfield::Vertex>& Source, TArray<FVector>& Vertices, TArray<int32>& Triangles,
                                    TArray<FVector>& Normals, TArray<FColor>& Colours)
{
    const int32 Count = static_cast<int32>(Source.size());
    Vertices.Reset(Count);
    Triangles.Reset(Count);
    Normals.Reset(Count);
    Colours.Reset(Count);
    for (int32 I = 0; I < Count; ++I)
    {
        const genfield::Vertex& V = Source[I];
        Vertices.Add(FVector(V.x, V.y, V.z));
        Normals.Add(FVector(V.nx, V.ny, V.nz));
        Colours.Add(FColor(V.colour.r, V.colour.g, V.colour.b, 0));
        Triangles.Add(I);
    }
}

namespace
{
FIntPoint GroundStreamingPoint(streaming::TileKey Key)
{
    return FIntPoint(static_cast<int32>(Key.x), static_cast<int32>(Key.y));
}

// Same name on every peer for the same tile, so the component is net-addressable.
FName GroundStreamingPartName(const TCHAR* Part, FIntPoint Point)
{
    return FName(*FString::Printf(TEXT("Ground%s_%d_%d"), Part, Point.X, Point.Y));
}

constexpr double GroundStreamingWarmUp = 5;       // Seconds before apply times and snaps count.
constexpr double GroundStreamingSnapCm = 50;      // A local jump this far beyond its velocity counts as a snap.
} // namespace

bool AGroundStreaming::Owns(const UPrimitiveComponent* Component) const
{
    return Component && Component->GetOwner() == this;
}

AGroundStreaming::AGroundStreaming()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Origin")));
}

void AGroundStreaming::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AGroundStreaming, Seed);
    DOREPLIFETIME(AGroundStreaming, Edits);
}

AGroundStreaming* AGroundStreaming::Find(const UWorld* World)
{
    if (!World)
        return nullptr;
    TActorIterator<AGroundStreaming> It(const_cast<UWorld*>(World));
    return It ? *It : nullptr;
}

void AGroundStreaming::Configure(const FGroundStreamingOptions& InOptions)
{
    Seed = InOptions.Seed;
}

void AGroundStreaming::BeginPlay()
{
    Super::BeginPlay();
    // Each peer reads its own detail, budget and forced delay. Only the server's seed counts.
    Options = FGroundStreamingOptions::FromCommandLine(FCommandLine::Get());
    if (const UGroundStreamingFeature* Feature = GetWorld()->GetSubsystem<UGroundStreamingFeature>())
        Source = Feature->GetSource();
    bSourced = Source.IsSet();
    Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Features/PineValley/Paint.Paint"));
    if (!Paint)
        Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"));
    if (UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")))
        if (UMaterialInstanceDynamic* Tint = UMaterialInstanceDynamic::Create(Base, this))
        {
            Tint->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.32f, 0.30f, 0.27f));
            Stone = Tint;
        }
    StartStream();
}

bool AGroundStreaming::StartStream()
{
    genfield::Field Field;
    if (bSourced)
    {
        if (!Source.Field(Field))
            return false; // Not ready on this peer yet; Tick asks again.
    }
    else
    {
        Field = streamcourse::field(Seed);
    }
    streaming::Config Config = streamcourse::config(GetNetMode() == NM_DedicatedServer, Options.DetailBias);
    Config.applyPerTick = static_cast<size_t>(Options.ApplyPerFrame);
    if (bSourced && Source.Tune)
        Source.Tune(Config);
    Stream = MakeUnique<streaming::Streamer>(Config, MoveTemp(Field));
    if (!Stream->error().empty())
    {
        UE_LOG(LogTemp, Error, TEXT("GroundStreaming refused: %s"), UTF8_TO_TCHAR(Stream->error().c_str()));
        Stream.Reset();
        bStartFailed = true;
        return false;
    }
    Mailbox = MakeShared<FMailbox, ESPMode::ThreadSafe>();
    // The server restores the edits saved by an earlier session; they replicate like new ones.
    if (HasAuthority())
        LoadSavedEdits();
    // A late joiner receives the edits before BeginPlay.
    ApplyReplicatedEdits();
    UE_LOG(LogTemp, Display, TEXT("GroundStreaming started %s seed %llu detail %d apply %d per frame (budget %.1f ms) slow load %.2f s on %s"),
           bSourced ? TEXT("another feature's ground") : TEXT("the course"), static_cast<unsigned long long>(Stream->field().seed),
           Options.DetailBias, Options.ApplyPerFrame, Options.ApplyBudgetMs, Options.SlowLoad,
           GetNetMode() == NM_Client ? TEXT("client") : TEXT("server"));
    return true;
}

void AGroundStreaming::EndPlay(const EEndPlayReason::Type Reason)
{
    // Running tasks keep the mailbox alive and their results are dropped with it.
    Stream.Reset();
    Mailbox.Reset();
    Super::EndPlay(Reason);
}

void AGroundStreaming::OnRep_Seed()
{
    if (Stream && !bSourced && Stream->field().seed != Seed)
    {
        Stream->setField(streamcourse::field(Seed));
        UE_LOG(LogTemp, Display, TEXT("GroundStreaming moved to seed %u"), Seed);
    }
}

void AGroundStreaming::OnRep_Edits()
{
    ApplyReplicatedEdits();
}

void AGroundStreaming::ApplyReplicatedEdits()
{
    if (!Stream)
        return;
    streaming::EditRecord::Map Record;
    for (const FGroundStreamingEdit& Edit : Edits)
        Record[{Edit.Tile.X, Edit.Tile.Y}].insert(Edit.Id);
    Stream->edits().assign(Record);
}

void AGroundStreaming::RemoveBoulder(streaming::TileKey Tile, uint64 Id)
{
    if (!HasAuthority() || !Stream || !Stream->edits().remove(Tile, Id))
        return;
    Edits.Add({GroundStreamingPoint(Tile), Id});
    UE_LOG(LogTemp, Display, TEXT("GroundStreaming removed boulder %016llx in tile %lld,%lld"), Id, static_cast<long long>(Tile.x),
           static_cast<long long>(Tile.y));
    SaveEdits();
}

FString AGroundStreaming::EditsPath() const
{
    if (Options.bNoSave)
        return FString();
    // Another feature's ground has its own field seed, so its edits never load into the course.
    const unsigned long long FileSeed = bSourced && Stream ? static_cast<unsigned long long>(Stream->field().seed) : Seed;
    return Options.EditsFile.IsEmpty() ? FPaths::ProjectSavedDir() / FString::Printf(TEXT("GroundStreaming-edits-%llu.txt"), FileSeed)
                                       : Options.EditsFile;
}

void AGroundStreaming::LoadSavedEdits()
{
    const FString Path = EditsPath();
    FString Text;
    if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Text, *Path))
    {
        UE_LOG(LogTemp, Display, TEXT("GroundStreaming edits: none loaded (%s)"), Path.IsEmpty() ? TEXT("saving off") : *Path);
        return;
    }
    const genfield::Field& Field = Stream->field();
    std::string Why;
    const std::optional<streaming::EditRecord::Map> Loaded = streaming::loadEdits(TCHAR_TO_UTF8(*Text), Field.seed, Field.version, &Why);
    if (!Loaded)
    {
        // Keep the refused file for inspection instead of overwriting it with the next save.
        const FString Aside = Path + TEXT(".refused");
        IFileManager::Get().Move(*Aside, *Path);
        UE_LOG(LogTemp, Warning, TEXT("GroundStreaming edits in %s refused (%s); moved to %s, starting without edits"), *Path,
               UTF8_TO_TCHAR(Why.c_str()), *Aside);
        return;
    }
    Edits.Reset();
    for (const auto& [Key, Ids] : *Loaded)
        for (const uint64_t Id : Ids)
            Edits.Add({GroundStreamingPoint(Key), Id});
    UE_LOG(LogTemp, Display, TEXT("GroundStreaming edits: loaded %d from %s"), Edits.Num(), *Path);
}

void AGroundStreaming::SaveEdits() const
{
    const FString Path = EditsPath();
    if (Path.IsEmpty() || !Stream)
        return;
    const genfield::Field& Field = Stream->field();
    const std::string Text = streaming::saveEdits(Stream->edits().all(), Field.seed, Field.version);
    // Written whole to a temporary file, then moved over the old one, so a crash never leaves half a file.
    const FString Temp = Path + TEXT(".tmp");
    if (!FFileHelper::SaveStringToFile(FString(UTF8_TO_TCHAR(Text.c_str())), *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
        !IFileManager::Get().Move(*Path, *Temp))
    {
        UE_LOG(LogTemp, Error, TEXT("GroundStreaming failed to save edits to %s"), *Path);
    }
    else
    {
        UE_LOG(LogTemp, Display, TEXT("GroundStreaming edits: saved %d to %s"), Edits.Num(), *Path);
    }
}

double AGroundStreaming::SurfaceZ(const FVector& World) const
{
    return Stream ? genfield::surfaceHeight(Stream->field(), World.X, World.Y) : 0.0;
}

void AGroundStreaming::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!Stream && (bStartFailed || !StartStream()))
        return;
    UWorld* World = GetWorld();
    const double Now = World->GetTimeSeconds();
    if (HasAuthority() && !bSourced)
    {
        if (Options.ReseedAfter > 0 && !bReseeded && Now > Options.ReseedAfter)
        {
            bReseeded = true;
            Seed += 1;
            OnRep_Seed();
        }
        if (Options.bTestEdit && !bEdited)
        {
            const streamcourse::TestEdit Edit = streamcourse::testEdit(Stream->field());
            const streaming::TileState* Tile = Stream->tile(Edit.tile);
            if (Edit.id && Tile && Tile->hasCollision)
            {
                bEdited = true;
                RemoveBoulder(Edit.tile, Edit.id);
            }
        }
    }

    std::vector<streaming::Rider> Riders;
    std::optional<uint32_t> Viewer;
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
    {
        const FVector At = It->GetActorLocation(), Velocity = It->GetVelocity();
        Riders.push_back({It->GetUniqueID(), At.X, At.Y, Velocity.X, Velocity.Y});
        if (It->IsLocallyControlled())
            Viewer = It->GetUniqueID();
    }
    std::vector<streaming::Rider> Streamed = Riders;
    if (bSourced && Source.Anchors)
        Source.Anchors(Streamed);
    const streaming::Update Changes = Stream->update(Streamed, Viewer);
    for (const streaming::TileKey& Key : Changes.retired)
        Release(Key);
    for (streaming::Job& Job : Stream->dispatch())
        Launch(MoveTemp(Job));

    std::vector<streaming::TileBuild> Done;
    {
        const double Clock = FPlatformTime::Seconds();
        FScopeLock Lock(&Mailbox->Lock);
        std::vector<FFinished> Waiting;
        for (FFinished& Finished : Mailbox->Done)
        {
            if (Finished.NotBefore <= Clock)
                Done.push_back(std::move(Finished.Build));
            else
                Waiting.push_back(std::move(Finished));
        }
        Mailbox->Done = std::move(Waiting);
    }
    for (streaming::TileBuild& Built : Done)
        Stream->complete(std::move(Built));

    const double Start = FPlatformTime::Seconds();
    for (const streaming::Apply& Apply : Stream->apply())
    {
        if (Apply.retire)
            Release(Apply.key);
        else
            Place(Apply);
    }
    const double ApplyMs = (FPlatformTime::Seconds() - Start) * 1000;
    WorstApplyMs = FMath::Max(WorstApplyMs, ApplyMs);
    if (Now > GroundStreamingWarmUp)
    {
        if (ApplyMs > Options.ApplyBudgetMs && ApplyMs > PeakApply)
            UE_LOG(LogTemp, Warning, TEXT("GroundStreaming apply over budget: %.2f ms against %.1f ms on %s"), ApplyMs,
                   Options.ApplyBudgetMs, GetNetMode() == NM_Client ? TEXT("client") : TEXT("server"));
        PeakApply = FMath::Max(PeakApply, ApplyMs);
    }
    UpdateBlockers(Riders);
    if (GetNetMode() == NM_Client)
        CountSnaps(*World, DeltaSeconds);
    if (Now >= NextReport)
    {
        NextReport = Now + 2;
        Report();
    }
}

void AGroundStreaming::CountSnaps(const UWorld& World, float DeltaSeconds)
{
    const AHorseRunner* Local = nullptr;
    for (TActorIterator<AHorseRunner> It(const_cast<UWorld*>(&World)); It; ++It)
        if (It->IsLocallyControlled())
        {
            Local = *It;
            break;
        }
    if (!Local)
    {
        bHaveLocal = false;
        return;
    }
    const FVector At = Local->GetActorLocation();
    if (bHaveLocal && World.GetTimeSeconds() > GroundStreamingWarmUp && DeltaSeconds < 0.1f)
    {
        const FVector Expected = LastLocal + LastLocalVelocity * DeltaSeconds;
        if (FVector::Dist2D(At, Expected) > GroundStreamingSnapCm)
            ++SnapCount;
    }
    LastLocal = At;
    LastLocalVelocity = Local->GetVelocity();
    bHaveLocal = true;
}

void AGroundStreaming::Launch(streaming::Job Job)
{
    // The forced slow load holds the finished result back instead of sleeping on a worker, so it
    // never starves the engine's own tasks.
    const double NotBefore = FPlatformTime::Seconds() + Options.SlowLoad;
    UE::Tasks::Launch(
        UE_SOURCE_LOCATION,
        [Job = MoveTemp(Job), Box = Mailbox, NotBefore,
         bSuppressBoulders = bSourced && Source.SuppressBoulders && Source.SuppressBoulders()]() {
            streaming::TileBuild Built = streaming::build(Job);
            if (bSuppressBoulders)
            {
                Built.boulders.clear();
                if (Built.hasCollision)
                    Built.checksum = streaming::solidsChecksum(Built.collision, Built.boulders);
            }
            FScopeLock Lock(&Box->Lock);
            Box->Done.push_back({std::move(Built), NotBefore});
        },
        UE::Tasks::ETaskPriority::BackgroundNormal);
}

FGroundStreamingTile& AGroundStreaming::Acquire(streaming::TileKey Key)
{
    const FIntPoint Point = GroundStreamingPoint(Key);
    if (FGroundStreamingTile* Existing = Tiles.Find(Point))
        return *Existing;
    FGroundStreamingTile Parts;
    // Named after the tile and net-addressable before registering, so the server and every client
    // can refer to the same component when a horse stands on it.
    Parts.Collision = NewObject<UProceduralMeshComponent>(this, GroundStreamingPartName(TEXT("Collision"), Point));
    Parts.Collision->SetNetAddressable();
    Parts.Collision->SetupAttachment(GetRootComponent());
    // Cook on the game thread, so the new collision exists in the frame the old one goes.
    Parts.Collision->bUseAsyncCooking = false;
    Parts.Collision->bUseComplexAsSimpleCollision = true;
    Parts.Collision->SetCollisionProfileName(TEXT("BlockAll"));
    Parts.Collision->SetGenerateOverlapEvents(false);
    Parts.Collision->SetHiddenInGame(true);
    Parts.Collision->SetCastShadow(false);
    Parts.Collision->RegisterComponent();

    Parts.Visual = NewObject<UProceduralMeshComponent>(this, GroundStreamingPartName(TEXT("Visual"), Point));
    Parts.Visual->SetupAttachment(GetRootComponent());
    Parts.Visual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Parts.Visual->RegisterComponent();

    Parts.Boulders = NewObject<UInstancedStaticMeshComponent>(this, GroundStreamingPartName(TEXT("Boulders"), Point));
    Parts.Boulders->SetNetAddressable();
    Parts.Boulders->SetupAttachment(GetRootComponent());
    Parts.Boulders->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    Parts.Boulders->SetCollisionProfileName(TEXT("BlockAll"));
    Parts.Boulders->SetGenerateOverlapEvents(false);
    if (Stone)
        Parts.Boulders->SetMaterial(0, Stone);
    Parts.Boulders->RegisterComponent();
    return Tiles.Add(Point, Parts);
}

void AGroundStreaming::Place(const streaming::Apply& Apply)
{
    const streaming::TileBuild& Built = *Apply.build;
    FGroundStreamingTile& Parts = Acquire(Apply.key);
    TArray<FVector> Vertices, Normals;
    TArray<int32> Triangles;
    TArray<FColor> Colours;
    const TArray<FVector2D> NoUVs;
    const TArray<FProcMeshTangent> NoTangents;
    if (Apply.collision)
    {
        // Replacing section 0 swaps the old collision for the new one within this call. An edit
        // that only removes a boulder leaves the heights alone, so skip the recook.
        if (!Parts.bLive || Parts.Surface != Built.surface)
        {
            GroundStreamingMesh::ToSection(Built.collision.vertices, Vertices, Triangles, Normals, Colours);
            Parts.Collision->CreateMeshSection(0, Vertices, Triangles, Normals, NoUVs, Colours, NoTangents, true);
            Parts.Surface = Built.surface;
        }
        Parts.bLive = true;
        Parts.Boulders->ClearInstances();
        TArray<FTransform> Stones;
        for (const streaming::Boulder& B : Built.boulders)
            // The engine cube is 100 cm and centred. Sink each block a tenth of its height.
            Stones.Add(FTransform(FRotator(0, B.yaw, 0), FVector(B.x, B.y, B.z + B.height * 0.4),
                                  FVector(B.radius / 50, B.radius / 60, B.height / 100)));
        Parts.Boulders->AddInstances(Stones, false, true);
        UE_LOG(LogTemp, Display, TEXT("GroundStreaming tile %lld,%lld solids %016llx boulders %d"), static_cast<long long>(Apply.key.x),
               static_cast<long long>(Apply.key.y), static_cast<unsigned long long>(Built.checksum), Stones.Num());
    }
    if (Apply.visual)
    {
        Parts.bLive = true;
        GroundStreamingMesh::ToSection(Built.visual, Vertices, Triangles, Normals, Colours);
        Parts.Visual->CreateMeshSection(0, Vertices, Triangles, Normals, NoUVs, Colours, NoTangents, false);
        if (Paint)
            Parts.Visual->SetMaterial(0, Paint);
    }
    if (bSourced && Source.ApplyTile && Apply.collision)
        Source.ApplyTile(Apply.key, Stream->field());
}

void AGroundStreaming::Release(streaming::TileKey Key)
{
    FGroundStreamingTile* Parts = Tiles.Find(GroundStreamingPoint(Key));
    if (!Parts || !Parts->bLive)
        return;
    if (bSourced && Source.RetireTile)
        Source.RetireTile(Key);
    Parts->Collision->ClearAllMeshSections();
    Parts->Visual->ClearAllMeshSections();
    Parts->Boulders->ClearInstances();
    Parts->Surface = 0;
    Parts->bLive = false;
    // The course has 30 tiles, so its sets stay for the session. Unbounded ground would collect a set
    // per tile ever visited, so past the limit a retired tile's set goes. Its components take unique
    // names as they go, so the tile can use its own names again when it returns.
    if (Tiles.Num() > Options.PoolLimit)
    {
        for (UPrimitiveComponent* Part : {static_cast<UPrimitiveComponent*>(Parts->Collision), static_cast<UPrimitiveComponent*>(Parts->Visual),
                                          static_cast<UPrimitiveComponent*>(Parts->Boulders)})
        {
            Part->DestroyComponent();
            Part->Rename(nullptr, this, REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
        }
        Tiles.Remove(GroundStreamingPoint(Key));
    }
}

void AGroundStreaming::UpdateBlockers(const std::vector<streaming::Rider>& Riders)
{
    const std::vector<streaming::TileKey> Missing = Stream->blockers(Riders);
    const genfield::Layout& L = Stream->field().layout;
    const double Half = L.patchSize / 2;
    int32 Used = 0;
    for (const streaming::TileKey& Key : Missing)
    {
        if (Used == Blockers.Num())
        {
            UBoxComponent* Box = NewObject<UBoxComponent>(this);
            Box->SetupAttachment(GetRootComponent());
            Box->SetCollisionObjectType(ECC_WorldStatic);
            Box->SetCollisionResponseToAllChannels(ECR_Block);
            // The camera and traces pass through; only bodies stop.
            Box->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
            Box->SetCollisionResponseToChannel(ECC_Visibility, ECR_Ignore);
            Box->SetHiddenInGame(true);
            Box->RegisterComponent();
            Blockers.Add(Box);
        }
        const FIntPoint Point = GroundStreamingPoint(Key);
        if (BlockerTiles.IsValidIndex(Used) && BlockerTiles[Used] == Point)
        {
            ++Used; // Already in place.
            continue;
        }
        if (BlockerTiles.Num() <= Used)
            BlockerTiles.SetNum(Used + 1);
        BlockerTiles[Used] = Point;
        UBoxComponent* Box = Blockers[Used++];
        const double CX = L.originX + (double(Key.x) + 0.5) * L.patchSize, CY = L.originY + (double(Key.y) + 0.5) * L.patchSize;
        // The course lies on the arena floor. Other ground can stand anywhere and slope, so the box
        // spans its lowest to highest corner as the course's box spans the floor: 1 m below to 5 m above.
        double Low = L.baseZ, High = L.baseZ;
        if (bSourced)
        {
            Low = High = genfield::detail::height(Stream->field(), CX, CY);
            for (const double DX : {-Half, Half})
                for (const double DY : {-Half, Half})
                {
                    const double Z = genfield::detail::height(Stream->field(), CX + DX, CY + DY);
                    Low = FMath::Min(Low, Z), High = FMath::Max(High, Z);
                }
        }
        const FVector Centre(CX, CY, (Low + High) / 2 + 200);
        Box->SetBoxExtent(FVector(Half, Half, (High - Low) / 2 + 300));
        Box->SetWorldLocation(Centre);
        Box->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    }
    for (int32 I = Used; I < Blockers.Num(); ++I)
        Blockers[I]->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    BlockerTiles.SetNum(Used);
    ActiveBlockers = Used;
}

void AGroundStreaming::Report()
{
    const streaming::Stats S = Stream->stats();
    UE_LOG(LogTemp, Display,
           TEXT("GroundStreaming resident %d (collision %d, bodies %d) required %d jobs queued %d running %d ready %d applied %llu "
                "evicted %llu cancelled %llu stale %llu blockers %d worst apply %.2f ms peak %.2f ms snaps %d on %s"),
           int32(S.resident), int32(S.collisionTiles), int32(S.collisionBodies), int32(S.required), int32(S.queued), int32(S.running),
           int32(S.ready), static_cast<unsigned long long>(S.applied), static_cast<unsigned long long>(S.evicted),
           static_cast<unsigned long long>(S.cancelled), static_cast<unsigned long long>(S.rejectedStale), ActiveBlockers, WorstApplyMs,
           PeakApply, SnapCount, GetNetMode() == NM_Client ? TEXT("client") : TEXT("server"));
    WorstApplyMs = 0;
}

void UGroundStreamingFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_Client)
        return;
    FActorSpawnParameters Params;
    Params.bDeferConstruction = true;
    auto* Streaming = World.SpawnActor<AGroundStreaming>(AGroundStreaming::StaticClass(), FTransform::Identity, Params);
    if (!Streaming)
        return;
    Streaming->Configure(FGroundStreamingOptions::FromCommandLine(FCommandLine::Get()));
    Streaming->FinishSpawning(FTransform::Identity);
}
