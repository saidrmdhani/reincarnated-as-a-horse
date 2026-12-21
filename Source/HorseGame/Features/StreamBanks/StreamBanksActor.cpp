#include "Features/StreamBanks/StreamBanksActor.h"

#include "Components/BoxComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/BiomeRecipes/BiomeRecipesActor.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/PineCorridor/PineCorridorFeature.h"
#include "Features/RockCover/RockCoverActor.h"
#include "Features/StreamFord/StreamFordActor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"

bool StreamBanksArt::PebblesFromCommandLine(const TCHAR* CommandLine)
{
    int32 Value = 1;
    FParse::Value(CommandLine, TEXT("BankPebbles="), Value);
    return Value != 0;
}

stream::Built StreamBanksArt::BuiltFrom(const AGenerationField& Field, const stream::Ground& Stream)
{
    stream::Built Out;
    // The feature owns the stream; the planner only reads it while this call's result is in use.
    Out.ground = std::shared_ptr<const stream::Ground>(std::shared_ptr<const stream::Ground>(), &Stream);
    Out.field = Field.Definition();
    return Out;
}

uint64 StreamBanksArt::SolidDigest(const banks::BankStones& Stones)
{
    uint64_t H = genfield::mix(banks::kVersion);
    auto Mm = [](double V) { return static_cast<uint64_t>(static_cast<int64_t>(std::llround(V * 10))); };
    for (const rocks::Stone& S : Stones.stones)
    {
        if (S.collision != rocks::Collision::Solid)
            continue;
        H = genfield::mix(H ^ S.id);
        H = genfield::mix(H ^ Mm(S.x) ^ (Mm(S.y) << 21) ^ (Mm(S.z) << 42));
        H = genfield::mix(H ^ Mm(S.footprint.halfLength + S.footprint.radius) ^ (Mm(S.footprint.halfWidth) << 21) ^ (Mm(S.footprint.height) << 42));
    }
    return H;
}

AStreamBanks::AStreamBanks()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickInterval = 0.25f;
    // Static, so the solid stones under it can be static and resolve as movement bases.
    USceneComponent* Origin = CreateDefaultSubobject<USceneComponent>(TEXT("Origin"));
    Origin->SetMobility(EComponentMobility::Static);
    SetRootComponent(Origin);
}

void AStreamBanks::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(AStreamBanks, bPebbles, COND_InitialOnly);
    DOREPLIFETIME(AStreamBanks, ServerDigest);
}

AStreamBanks* AStreamBanks::Find(const UWorld* World)
{
    if (!World)
        return nullptr;
    TActorIterator<AStreamBanks> It(const_cast<UWorld*>(World));
    return It ? *It : nullptr;
}

AStreamBanks* AStreamBanks::CreateStreamed(UWorld& World, const stream::Built& Built, const banks::Preset& Preset)
{
    banks::BankStones Plan = banks::bankStones(Built, Preset);
    if (!Plan.error.empty())
    {
        UE_LOG(LogTemp, Error, TEXT("StreamBanks streamed plan refused: %s"), UTF8_TO_TCHAR(Plan.error.c_str()));
        return nullptr;
    }
    FActorSpawnParameters Params;
    Params.bDeferConstruction = true;
    AStreamBanks* Actor = World.SpawnActor<AStreamBanks>(AStreamBanks::StaticClass(), FTransform::Identity, Params);
    if (!Actor)
        return nullptr;
    Actor->SetReplicates(false);
    Actor->bStreamed = true;
    Actor->bBuilt = true;
    Actor->StreamedPlan = std::move(Plan);
    Actor->Digest = StreamBanksArt::SolidDigest(Actor->StreamedPlan);
    if (Actor->StreamedPlan.landmark)
    {
        const rocks::Stone& LandmarkStone = *Actor->StreamedPlan.landmark;
        Actor->bHasLandmark = true;
        Actor->Landmark = FVector(LandmarkStone.x, LandmarkStone.y, LandmarkStone.z);
        Actor->LandmarkReach = static_cast<float>(LandmarkStone.footprint.radius);
    }
    Actor->FinishSpawning(FTransform::Identity);
    Actor->SetActorTickEnabled(false);
    return Actor;
}

void AStreamBanks::ApplyStreamedTile(genfield::PatchId Patch)
{
    if (!bStreamed)
        return;
    const FIntPoint Key(static_cast<int32>(Patch.x), static_cast<int32>(Patch.y));
    if (StreamedTiles.Contains(Key))
        return; // A visual LOD refresh must not duplicate this tile's solids or instances.
    FStreamBankTile& Tile = StreamedTiles.Add(Key);
    const std::vector<rocks::Stone> Stones = banks::stonesForPatch(StreamedPlan, Patch);
    TMap<FString, UStaticMesh*> Imported;
    TMap<FString, UInstancedStaticMeshComponent*> ByMesh;
    const bool bDraw = FApp::CanEverRender() && GetNetMode() != NM_DedicatedServer;
    UStaticMesh* SphereMesh = bDraw ? LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere")) : nullptr;
    UStaticMesh* CubeMesh = bDraw ? LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")) : nullptr;
    UMaterialInterface* Basic = bDraw ? LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")) : nullptr;
    for (const rocks::Stone& S : Stones)
    {
        if (S.collision == rocks::Collision::Solid)
        {
            FVector Extent;
            float Radius;
            const FTransform At = RockCoverArt::CollisionTransform(S, Extent, Radius);
            const FName Name(*FString::Printf(TEXT("Bank_%016llx"), static_cast<unsigned long long>(S.id)));
            UShapeComponent* Shape;
            if (S.footprint.box)
            {
                auto* Box = NewObject<UBoxComponent>(this, Name);
                Box->SetBoxExtent(Extent, false);
                Shape = Box;
            }
            else
            {
                auto* Sphere = NewObject<USphereComponent>(this, Name);
                Sphere->SetSphereRadius(Radius, false);
                Shape = Sphere;
            }
            RockCoverArt::ConfigureSolid(*Shape);
            Shape->SetupAttachment(GetRootComponent());
            Shape->SetWorldTransform(At);
            Shape->SetNetAddressable();
            Shape->RegisterComponent();
            Tile.Solids.Add(Shape);
        }
        if (!bDraw)
            continue;
        const FString Path = RockCoverArt::MeshPath(S);
        if (!Imported.Contains(Path))
            Imported.Add(Path, LoadObject<UStaticMesh>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet));
        UStaticMesh* Mesh = Imported.FindRef(Path);
        FTransform At(FRotator(0, S.yaw, 0), FVector(S.x, S.y, S.z), FVector(S.scale[0], S.scale[1], S.scale[2]));
        FString BatchKey = Path;
        if (!Mesh)
        {
            const rocks::Size M = rocks::kModelled[S.shape];
            const bool bRound = !S.footprint.box;
            Mesh = bRound ? SphereMesh : CubeMesh;
            At.SetScale3D(FVector(S.scale[0] * M.x, S.scale[1] * M.y, S.scale[2] * M.z) / 100);
            At.AddToTranslation(FVector(0, 0, S.scale[2] * M.z / 2));
            BatchKey = bRound ? TEXT("Sphere") : TEXT("Cube");
        }
        UInstancedStaticMeshComponent*& Batch = ByMesh.FindOrAdd(BatchKey);
        if (!Batch)
        {
            Batch = NewObject<UInstancedStaticMeshComponent>(this);
            Batch->SetupAttachment(GetRootComponent());
            Batch->SetStaticMesh(Mesh);
            RockCoverArt::ConfigureBatch(*Batch);
            if (BatchKey == TEXT("Sphere") || BatchKey == TEXT("Cube"))
                if (UMaterialInstanceDynamic* Tint = UMaterialInstanceDynamic::Create(Basic, this))
                {
                    Tint->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.27f, 0.26f, 0.24f));
                    Batch->SetMaterial(0, Tint);
                }
            Batch->RegisterComponent();
            Tile.Batches.Add(Batch);
        }
        Batch->AddInstance(At, true);
    }
}

void AStreamBanks::RetireStreamedTile(genfield::PatchId Patch)
{
    if (!bStreamed)
        return;
    const FIntPoint Key(static_cast<int32>(Patch.x), static_cast<int32>(Patch.y));
    FStreamBankTile* Tile = StreamedTiles.Find(Key);
    if (!Tile)
        return;
    for (UShapeComponent* Shape : Tile->Solids)
    {
        Shape->DestroyComponent();
        Shape->Rename(nullptr, this, REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
    }
    for (UInstancedStaticMeshComponent* Batch : Tile->Batches)
        Batch->DestroyComponent();
    StreamedTiles.Remove(Key);
}

void AStreamBanks::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (bBuilt)
        return;
    const UStreamFordFeature* StreamFeature = GetWorld()->GetSubsystem<UStreamFordFeature>();
    const AGenerationField* Field = AGenerationField::Find(GetWorld());
    if (!StreamFeature || !StreamFeature->IsReady() || !StreamFeature->GetStream() || !Field || !Field->IsBuilt())
        return;
    Build(*Field, *StreamFeature->GetStream());
    SetActorTickEnabled(false);
}

void AStreamBanks::Build(const AGenerationField& Field, const stream::Ground& Stream)
{
    const stream::Built Built = StreamBanksArt::BuiltFrom(Field, Stream);
    banks::Preset Preset = banks::bankPreset();
    Preset.pebbles = bPebbles;
    const banks::BankStones Stones = banks::bankStones(Built, Preset);
    bBuilt = true;
    if (!Stones.error.empty())
    {
        UE_LOG(LogTemp, Error, TEXT("StreamBanks refused: %s"), UTF8_TO_TCHAR(Stones.error.c_str()));
        return;
    }
    // Collision on every peer, server included, from footprints alone, named from stable ids.
    for (const rocks::Stone& S : Stones.stones)
    {
        if (S.collision != rocks::Collision::Solid)
            continue;
        FVector Extent;
        float Radius;
        const FTransform At = RockCoverArt::CollisionTransform(S, Extent, Radius);
        const FName Name(*FString::Printf(TEXT("Bank_%016llx"), static_cast<unsigned long long>(S.id)));
        UShapeComponent* Shape = nullptr;
        if (S.footprint.box)
        {
            auto* Box = NewObject<UBoxComponent>(this, Name);
            Box->SetBoxExtent(Extent, false);
            Shape = Box;
        }
        else
        {
            auto* Sphere = NewObject<USphereComponent>(this, Name);
            Sphere->SetSphereRadius(Radius, false);
            Shape = Sphere;
        }
        RockCoverArt::ConfigureSolid(*Shape);
        Shape->SetWorldTransform(At);
        Shape->SetupAttachment(GetRootComponent());
        Shape->SetNetAddressable();
        Shape->RegisterComponent();
        Solids.Add(Shape);
    }
    if (Stones.landmark)
    {
        bHasLandmark = true;
        Landmark = FVector(Stones.landmark->x, Stones.landmark->y, Stones.landmark->z);
        LandmarkReach = static_cast<float>(Stones.landmark->footprint.radius);
    }
    // Rendering peers draw every stone with RockCover's meshes, or engine shapes until imported.
    int32 Fallbacks = 0;
    if (FApp::CanEverRender() && GetNetMode() != NM_DedicatedServer)
    {
        UStaticMesh* SphereMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
        UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
        UMaterialInterface* Basic = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
        TMap<FString, UStaticMesh*> Imported;
        TMap<FString, UInstancedStaticMeshComponent*> ByMesh;
        for (const rocks::Stone& S : Stones.stones)
        {
            const FString Path = RockCoverArt::MeshPath(S);
            if (!Imported.Contains(Path))
                Imported.Add(Path, LoadObject<UStaticMesh>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet));
            UStaticMesh* Mesh = Imported.FindRef(Path);
            FTransform At(FRotator(0, S.yaw, 0), FVector(S.x, S.y, S.z), FVector(S.scale[0], S.scale[1], S.scale[2]));
            FString Key = Path;
            if (!Mesh)
            {
                const rocks::Size M = rocks::kModelled[S.shape];
                const bool bRound = !S.footprint.box;
                Mesh = bRound ? SphereMesh : CubeMesh;
                At.SetScale3D(FVector(S.scale[0] * M.x, S.scale[1] * M.y, S.scale[2] * M.z) / 100);
                At.AddToTranslation(FVector(0, 0, S.scale[2] * M.z / 2));
                Key = bRound ? TEXT("Sphere") : TEXT("Cube");
                ++Fallbacks;
            }
            UInstancedStaticMeshComponent*& Batch = ByMesh.FindOrAdd(Key);
            if (!Batch)
            {
                Batch = NewObject<UInstancedStaticMeshComponent>(this);
                Batch->SetupAttachment(GetRootComponent());
                Batch->SetStaticMesh(Mesh);
                RockCoverArt::ConfigureBatch(*Batch);
                if (Key == TEXT("Sphere") || Key == TEXT("Cube"))
                    if (UMaterialInstanceDynamic* Tint = UMaterialInstanceDynamic::Create(Basic, this))
                    {
                        Tint->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.27f, 0.26f, 0.24f));
                        Batch->SetMaterial(0, Tint);
                    }
                Batch->RegisterComponent();
                Batches.Add(Batch);
            }
            Batch->AddInstance(At, true);
        }
    }
    Digest = StreamBanksArt::SolidDigest(Stones);
    if (HasAuthority())
    {
        ServerDigest = Digest;
        SpawnCover(Built, Preset, Stones);
    }
    UE_LOG(LogTemp, Display, TEXT("StreamBanks built on %s: %d stones, %d solid, %d batches, %d engine-shape fallbacks, landmark %s, digest %016llx"),
           HasAuthority() ? TEXT("server") : TEXT("client"), static_cast<int32>(Stones.stones.size()), Solids.Num(), Batches.Num(), Fallbacks,
           bHasLandmark ? *Landmark.ToCompactString() : TEXT("none"), static_cast<unsigned long long>(Digest));
}

void AStreamBanks::SpawnCover(const stream::Built& Built, const banks::Preset& Preset, const banks::BankStones& Stones)
{
    if (ABiomeRecipes::Find(GetWorld()))
    {
        UE_LOG(LogTemp, Error, TEXT("StreamBanks: a BiomeRecipes actor already exists; enable StreamBanks instead of BiomeRecipes"));
        return;
    }
    if (GetWorld()->GetSubsystem<UPineCorridorFeature>())
    {
        const auto Error = corridor::validate(Built.field.layout, {});
        if (Error.empty())
        {
            PineCorridorArt::Spawn(*GetWorld(), banks::reserveBanks(corridor::recipe(*Built.ground), Built.field.layout, Preset, Stones));
            return;
        }
        UE_LOG(LogTemp, Warning, TEXT("StreamBanks using default cover: %s"), UTF8_TO_TCHAR(Error.c_str()));
    }
    FActorSpawnParameters Params;
    Params.bDeferConstruction = true;
    auto* Biome = GetWorld()->SpawnActor<ABiomeRecipes>(ABiomeRecipes::StaticClass(), FTransform::Identity, Params);
    if (!Biome)
        return;
    BiomeRecipesArt::FDefinition Definition;
    Definition.From = BiomeRecipesArt::PresetIndex(UTF8_TO_TCHAR(Preset.cover.c_str()));
    Definition.To = BiomeRecipesArt::NoPreset;
    Definition.bVista = false; // The stream's own clearances keep the views open.
    Biome->Configure(Definition);
    // The same overrides banks::coverRecipe plans with, so the cover matches the offline plan.
    Biome->ConfigureOverrides(banks::coverRecipe(Built, Preset, Stones).overrides);
    Biome->FinishSpawning(FTransform::Identity);
}

void UStreamBanksFeature::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    FString List;
    FParse::Value(FCommandLine::Get(), TEXT("PastureFeatures="), List, false);
    if (IsListed(List, TEXT("GlobeEntry")))
        return; // GlobeEntry owns the streamed ford, not the GenerationField fixture.
    if (!Collection.InitializeDependency<UStreamFordFeature>())
        UE_LOG(LogTemp, Warning, TEXT("StreamBanks needs -PastureFeatures=GenerationField,StreamFord as well"));
}

void UStreamBanksFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    FString List;
    FParse::Value(FCommandLine::Get(), TEXT("PastureFeatures="), List, false);
    if (IsListed(List, TEXT("GlobeEntry")))
        return; // The streaming source creates local tile actors on every peer.
    if (World.GetNetMode() == NM_Client)
        return;
    if (IsListed(List, TEXT("BiomeRecipes")))
        UE_LOG(LogTemp, Warning, TEXT("StreamBanks plants its own BiomeRecipes cover; drop BiomeRecipes from -PastureFeatures"));
    FActorSpawnParameters Params;
    Params.bDeferConstruction = true;
    auto* Banks = World.SpawnActor<AStreamBanks>(AStreamBanks::StaticClass(), FTransform::Identity, Params);
    if (!Banks)
    {
        UE_LOG(LogTemp, Error, TEXT("StreamBanks could not spawn its actor"));
        return;
    }
    Banks->Configure(StreamBanksArt::PebblesFromCommandLine(FCommandLine::Get()));
    Banks->FinishSpawning(FTransform::Identity);
}
