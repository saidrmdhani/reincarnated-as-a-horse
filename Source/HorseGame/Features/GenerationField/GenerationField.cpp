#include "Features/GenerationField/GenerationField.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "TimerManager.h"
#include "UObject/UObjectIterator.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "ProceduralMeshComponent.h"

void GenerationFieldMesh::ToSection(const genfield::Surface& Surface, TArray<FVector>& Vertices, TArray<int32>& Triangles,
                                    TArray<FVector>& Normals, TArray<FColor>& Colours)
{
    const int32 Count = static_cast<int32>(Surface.vertices.size());
    Vertices.Reset(Count);
    Triangles.Reset(Count);
    Normals.Reset(Count);
    Colours.Reset(Count);
    for (int32 I = 0; I < Count; ++I)
    {
        const genfield::Vertex& V = Surface.vertices[I];
        Vertices.Add(FVector(V.x, V.y, V.z));
        Normals.Add(FVector(V.nx, V.ny, V.nz));
        Colours.Add(FColor(V.colour.r, V.colour.g, V.colour.b, 0));
        Triangles.Add(I);
    }
}

void GenerationFieldMesh::ToPaintUVs(const genfield::Surface& Surface, TArray<FVector2D>& UV0, TArray<FVector2D>& UV1,
                                     TArray<FVector2D>& UV2)
{
    const int32 Count = static_cast<int32>(Surface.vertices.size());
    UV0.Reset(Count);
    UV1.Reset(Count);
    UV2.Reset(Count);
    for (const genfield::Vertex& V : Surface.vertices)
    {
        UV0.Add(FVector2D(V.x / 100.0, V.y / 100.0));
        UV1.Add(FVector2D(V.family / 16.0, 0.0));
        UV2.Add(FVector2D(V.drain, V.contact));
    }
}

std::vector<genfield::Occluder> GenerationFieldMesh::GatherOccluders(const UWorld& World, const genfield::Field& Field)
{
    const genfield::Layout& L = Field.layout;
    const FBox2D Area(FVector2D(L.originX, L.originY),
                      FVector2D(L.originX + L.patchesX * L.patchSize, L.originY + L.patchesY * L.patchSize));
    std::vector<genfield::Occluder> Out;
    constexpr size_t MaxOccluders = 6000;
    auto Consider = [&](const FBox& Box) {
        const FVector Size = Box.GetSize();
        if (Out.size() >= MaxOccluders || Size.Z < 45 || Size.X > 3000 || Size.Y > 3000)
            return; // Grass and flowers, or backdrops and floors.
        const FVector Centre = Box.GetCenter();
        if (!Area.ExpandBy(200).IsInside(FVector2D(Centre)))
            return;
        // Only what stands on the ground: a crown or rail raised above it shades less, then not at all.
        const double Gap = Box.Min.Z - genfield::surfaceHeight(Field, Centre.X, Centre.Y);
        if (Gap > 140)
            return;
        genfield::Occluder O;
        O.x = Centre.X, O.y = Centre.Y;
        O.halfX = Size.X / 2, O.halfY = Size.Y / 2;
        O.reach = FMath::Clamp(Size.Z * 0.45, 35.0, 180.0);
        O.strength = 0.55 * FMath::SmoothStep(45.0, 160.0, Size.Z) * (1 - FMath::SmoothStep(0.0, 140.0, FMath::Max(Gap, 0.0)));
        if (O.strength > 0.03)
            Out.push_back(O);
    };
    for (TObjectIterator<UStaticMeshComponent> It; It; ++It)
    {
        const UStaticMeshComponent* Mesh = *It;
        if (Mesh->GetWorld() != &World || !Mesh->IsRegistered() || !Mesh->IsVisible() || Mesh->bHiddenInGame ||
            Mesh->IsSimulatingPhysics() || !Mesh->GetStaticMesh() || (Mesh->GetOwner() && Mesh->GetOwner()->IsA<APawn>()))
            continue;
        if (const auto* Instances = Cast<UInstancedStaticMeshComponent>(Mesh))
        {
            const FBox Local = Mesh->GetStaticMesh()->GetBoundingBox();
            if (!Area.ExpandBy(200).Intersect(FBox2D(FVector2D(Instances->Bounds.GetBox().Min), FVector2D(Instances->Bounds.GetBox().Max))))
                continue;
            for (int32 I = 0, N = Instances->GetInstanceCount(); I < N; ++I)
            {
                FTransform T;
                if (Instances->GetInstanceTransform(I, T, true))
                    Consider(Local.TransformBy(T));
            }
        }
        else
            Consider(Mesh->Bounds.GetBox());
    }
    return Out;
}

genfield::Field GenerationFieldMesh::FromCommandLine(const TCHAR* CommandLine)
{
    genfield::Field Result;
    uint32 Seed = 73;
    FParse::Value(CommandLine, TEXT("FieldSeed="), Seed);
    Result.seed = Seed;
    FString Preset;
    if (FParse::Value(CommandLine, TEXT("FieldPreset="), Preset) && Preset.Equals(TEXT("Flat"), ESearchCase::IgnoreCase))
        Result.preset = genfield::Preset::Flat;
    FString Patches;
    if (FParse::Value(CommandLine, TEXT("FieldPatches="), Patches))
    {
        FString X, Y;
        if (Patches.Split(TEXT("x"), &X, &Y))
        {
            Result.layout.patchesX = FCString::Atoi(*X);
            Result.layout.patchesY = FCString::Atoi(*Y);
        }
    }
    return Result;
}

namespace
{
// The packed order. Patch counts replicate separately, as before.
double genfield::Layout::*const PackedLayoutFields[] = {
    &genfield::Layout::originX, &genfield::Layout::originY, &genfield::Layout::patchSize, &genfield::Layout::cell,
    &genfield::Layout::baseZ, &genfield::Layout::runout, &genfield::Layout::relief, &genfield::Layout::hillX,
    &genfield::Layout::hillY, &genfield::Layout::hillRadius, &genfield::Layout::hillHeight, &genfield::Layout::pathY,
    &genfield::Layout::pathHalfWidth, &genfield::Layout::pathFeather, &genfield::Layout::pathBend, &genfield::Layout::keepOutX,
    &genfield::Layout::keepOutY, &genfield::Layout::keepOutRadius,
};
} // namespace

TArray<double> GenerationFieldMesh::PackLayout(const genfield::Layout& Layout)
{
    TArray<double> Values;
    for (double genfield::Layout::*Member : PackedLayoutFields)
        Values.Add(Layout.*Member);
    return Values;
}

bool GenerationFieldMesh::UnpackLayout(const TArray<double>& Values, genfield::Layout& Layout)
{
    if (Values.Num() != int32(UE_ARRAY_COUNT(PackedLayoutFields)))
        return false;
    for (int32 I = 0; I < Values.Num(); ++I)
        Layout.*PackedLayoutFields[I] = Values[I];
    return true;
}

AGenerationField::AGenerationField()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = false;
    Ground = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Ground"));
    SetRootComponent(Ground);
    // Collision must exist the moment a horse can reach it, so cook on the game thread.
    Ground->bUseAsyncCooking = false;
    Ground->bUseComplexAsSimpleCollision = true;
    Ground->SetCollisionProfileName(TEXT("BlockAll"));
}

void AGenerationField::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(AGenerationField, Seed, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGenerationField, Preset, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGenerationField, Patches, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGenerationField, Layout, COND_InitialOnly);
}

AGenerationField* AGenerationField::Find(const UWorld* World)
{
    if (!World)
        return nullptr;
    TActorIterator<AGenerationField> It(const_cast<UWorld*>(World));
    return It ? *It : nullptr;
}

void AGenerationField::Configure(const genfield::Field& Definition)
{
    Seed = uint32(Definition.seed); // The adapter replicates 32-bit seeds.
    Preset = uint8(Definition.preset);
    Patches = FIntPoint(Definition.layout.patchesX, Definition.layout.patchesY);
    const TArray<double> Packed = GenerationFieldMesh::PackLayout(Definition.layout);
    // The default layout replicates as an empty array, so existing callers send nothing new.
    Layout = Packed == GenerationFieldMesh::PackLayout(genfield::Layout()) ? TArray<double>() : Packed;
}

void AGenerationField::BeginPlay()
{
    Super::BeginPlay();
    // A client receives the initial properties before BeginPlay, so both sides build here.
    Rebuild();
}

void AGenerationField::OnRep_Definition()
{
    if (HasActorBegunPlay())
        Rebuild();
}

void AGenerationField::WhenBuilt(TFunction<void(AGenerationField&)> Callback)
{
    if (bBuilt)
        Callback(*this);
    else
        Waiting.Add(MoveTemp(Callback));
}

void AGenerationField::Rebuild()
{
    genfield::Field Next;
    Next.seed = uint32(Seed);
    Next.preset = genfield::Preset(Preset);
    if (Layout.Num() && !GenerationFieldMesh::UnpackLayout(Layout, Next.layout))
    {
        UE_LOG(LogTemp, Error, TEXT("GenerationField refused: a packed layout needs %d values, got %d"),
               GenerationFieldMesh::PackLayout(genfield::Layout()).Num(), Layout.Num());
        return;
    }
    Next.layout.patchesX = Patches.X;
    Next.layout.patchesY = Patches.Y;
    if (const UGenerationFieldFeature* Feature = GetWorld() ? GetWorld()->GetSubsystem<UGenerationFieldFeature>() : nullptr;
        Feature && !Feature->ApplySource(Next))
    {
        UE_LOG(LogTemp, Display, TEXT("GenerationField waiting for its ground source"));
        return;
    }
    if (bBuilt && Next.seed == Field.seed && Next.preset == Field.preset && Next.layout.patchesX == Field.layout.patchesX &&
        Next.layout.patchesY == Field.layout.patchesY && Next.ground == Field.ground &&
        GenerationFieldMesh::PackLayout(Next.layout) == GenerationFieldMesh::PackLayout(Field.layout))
        return;
    if (const std::string Error = genfield::validate(Next); !Error.empty())
    {
        UE_LOG(LogTemp, Error, TEXT("GenerationField refused: %s"), UTF8_TO_TCHAR(Error.c_str()));
        return;
    }
    Field = Next;
    bBuilt = false;
    // The actor spawns at the world origin and field vertices are already in world space.
    Ground->ClearAllMeshSections();
    // Pine Valley's matte vertex-colour material, with an engine fallback for stripped builds.
    UMaterialInterface* Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Features/PineValley/Paint.Paint"));
    if (!Paint)
        Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"));
    const TArray<FVector2D> NoUVs;
    const TArray<FProcMeshTangent> NoTangents;
    uint64 Digest = genfield::mix(Field.seed);
    TArray<FVector> Vertices, Normals;
    TArray<int32> Triangles;
    TArray<FColor> Colours;
    TArray<FVector2D> UV0, UV1, UV2;
    int32 Section = 0;
    for (int32 PY = 0; PY < Field.layout.patchesY; ++PY)
        for (int32 PX = 0; PX < Field.layout.patchesX; ++PX, ++Section)
        {
            const genfield::Surface Surface = genfield::build(Field, genfield::patchRegion(Field, PX, PY));
            if (!Surface.ok())
            {
                UE_LOG(LogTemp, Error, TEXT("GenerationField patch %d,%d failed: %s"), PX, PY, UTF8_TO_TCHAR(Surface.error.c_str()));
                return;
            }
            Digest = genfield::mix(Digest ^ genfield::checksum(Surface));
            GenerationFieldMesh::ToSection(Surface, Vertices, Triangles, Normals, Colours);
            GenerationFieldMesh::ToPaintUVs(Surface, UV0, UV1, UV2);
            Ground->CreateMeshSection(Section, Vertices, Triangles, Normals, UV0, UV1, UV2, NoUVs, Colours, NoTangents, true);
            if (Paint)
                Ground->SetMaterial(Section, Paint);
        }
    BuiltChecksum = Digest;
    bBuilt = true;
    const TCHAR* NetSide = GetNetMode() == NM_Client ? TEXT("client") : TEXT("server");
    UE_LOG(LogTemp, Display, TEXT("GenerationField built seed %u version %u preset %s patches %dx%d checksum %016llx on %s%s"),
           uint32(Field.seed), Field.version, Field.preset == genfield::Preset::Flat ? TEXT("Flat") : TEXT("Hill"),
           Field.layout.patchesX, Field.layout.patchesY, BuiltChecksum, NetSide, Layout.Num() ? TEXT(", caller layout") : TEXT(""));
    for (auto& Callback : TArray<TFunction<void(AGenerationField&)>>(MoveTemp(Waiting)))
        Callback(*this);
    BakedOccluders = 0; // Built with hollows only.
    BakeContact(0);
}

void AGenerationField::BakeContact(int32 Pass)
{
    UWorld* World = GetWorld();
    if (!World || !bBuilt || GetNetMode() == NM_DedicatedServer)
        return;
    const std::vector<genfield::Occluder> Occluders = GenerationFieldMesh::GatherOccluders(*World, Field);
    // Cover that arrives later (a late WhenBuilt caller) gets a second look; stop once it settles.
    if (Pass < 2)
    {
        FTimerHandle Next;
        World->GetTimerManager().SetTimer(Next, FTimerDelegate::CreateWeakLambda(this, [this, Pass] { BakeContact(Pass + 1); }),
                                          Pass == 0 ? 1.0f : 4.0f, false);
    }
    if (int32(Occluders.size()) == BakedOccluders)
        return;
    BakedOccluders = int32(Occluders.size());
    TArray<FVector2D> UV0, UV1, UV2;
    int32 Section = 0;
    for (int32 PY = 0; PY < Field.layout.patchesY; ++PY)
        for (int32 PX = 0; PX < Field.layout.patchesX; ++PX, ++Section)
        {
            FProcMeshSection* Mesh = Ground->GetProcMeshSection(Section);
            const genfield::Surface Surface = genfield::build(Field, genfield::patchRegion(Field, PX, PY), Occluders);
            if (!Mesh || !Surface.ok() || Mesh->ProcVertexBuffer.Num() != int32(Surface.vertices.size()))
                return;
            GenerationFieldMesh::ToPaintUVs(Surface, UV0, UV1, UV2);
            // Colours and UVs only: positions and collision stay as cooked.
            for (int32 I = 0; I < Mesh->ProcVertexBuffer.Num(); ++I)
            {
                const genfield::Vertex& V = Surface.vertices[I];
                FProcMeshVertex& Out = Mesh->ProcVertexBuffer[I];
                Out.Color = FColor(V.colour.r, V.colour.g, V.colour.b, 0);
                Out.UV1 = UV1[I];
                Out.UV2 = UV2[I];
            }
        }
    Ground->MarkRenderStateDirty();
    UE_LOG(LogTemp, Display, TEXT("GenerationField baked contact shade from %d occluders"), BakedOccluders);
}

void UGenerationFieldFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_Client)
        return;
    FActorSpawnParameters Params;
    Params.bDeferConstruction = true;
    auto* Field = World.SpawnActor<AGenerationField>(AGenerationField::StaticClass(), FTransform::Identity, Params);
    if (!Field)
        return;
    Field->Configure(GenerationFieldMesh::FromCommandLine(FCommandLine::Get()));
    Field->FinishSpawning(FTransform::Identity);
}
