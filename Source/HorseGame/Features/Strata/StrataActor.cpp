#include "Features/Strata/StrataActor.h"

#include "Components/BoxComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Features/PlanetGround/PlanetGroundActor.h"
#include "Features/RockCover/RockCoverActor.h"
#include "Features/StreamFord/StreamFordActor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "ProceduralMeshComponent.h"
#include "TimerManager.h"

StrataArt::FRequest StrataArt::FromCommandLine(const TCHAR* CommandLine)
{
    FRequest Out;
    FString Name;
    strata::Rock Rock;
    if (FParse::Value(CommandLine, TEXT("StrataRock="), Name))
    {
        if (strata::rockFromName(TCHAR_TO_UTF8(*Name), Rock))
            Out.Rock = uint8(Rock);
        else
            UE_LOG(LogTemp, Warning, TEXT("Strata: unknown -StrataRock=%s; using the history's rock"), *Name);
    }
    FParse::Value(CommandLine, TEXT("StrataSeed="), Out.Salt);
    Out.bFault = FParse::Param(CommandLine, TEXT("StrataFault"));
    FParse::Value(CommandLine, TEXT("StrataThrow="), Out.Throw);
    Out.Throw = FMath::Clamp(Out.Throw, 10.f, 250.f);
    return Out;
}

strata::History StrataArt::HistoryFor(const genfield::Field& Field, const FRequest& Request, const planetground::Snapshot* Snap, int32 Face,
                                      double PlanetX, double PlanetY)
{
    const uint64 Salt = genfield::mix(Field.seed ^ (uint64(Request.Salt) << 32));
    strata::History H = Request.bFault ? strata::faultSceneHistory(Salt)
                        : Snap && Snap->world ? strata::fromPlanet(*Snap, Face, PlanetX, PlanetY)
                                              : strata::authored(strata::Rock::Sandstone, strata::Boundary::Convergent, 300, 20, Salt);
    if (Snap && Snap->world && !Request.bFault && Request.Salt)
        H.salt = genfield::mix(H.salt ^ Salt);
    if (Request.Rock < uint8(strata::Rock::Count) && !Request.bFault)
        H.rock = strata::Rock(Request.Rock);
    return H;
}

strata::Design StrataArt::DesignFor(const strata::History& History, const genfield::Layout& Layout, const FRequest& Request)
{
    return Request.bFault ? strata::faultScene(History, Layout, Request.Throw) : strata::design(History);
}

FTransform StrataArt::OutcropCollision(const strata::Outcrop& O, FVector& OutExtent)
{
    OutExtent = FVector(O.halfLength, O.halfWidth, O.height / 2);
    return FTransform(FRotator(0, O.yaw, 0), FVector(O.x, O.y, O.z + O.height / 2));
}

FTransform StrataArt::OutcropVisual(const strata::Outcrop& O)
{
    // A ledge mesh for bedded rock, a boulder mesh for granite tors and shingle stacks.
    const bool bBlock = O.look.section == strata::Section::Blocky || O.look.section == strata::Section::Rounded ||
                        O.look.section == strata::Section::Waterworn;
    const rocks::Size M = rocks::kModelled[bBlock ? rocks::Boulder : rocks::Ledge];
    // The dip tilts the beds about the long axis; the box stays upright for collision.
    return FTransform(FRotator(O.look.pitch, O.yaw, O.look.roll), FVector(O.x, O.y, O.z),
                      FVector(2 * O.halfLength / M.x, 2 * O.halfWidth / M.y, O.height / M.z));
}

rocks::Stone StrataArt::MeshStone(rocks::Shape Shape, const strata::Look& Look)
{
    rocks::Stone S;
    S.shape = Shape;
    S.mineral = Look.mesh;
    S.worn = Look.worn;
    S.mossy = Look.mossy && Shape >= rocks::Slab;
    return S;
}

void StrataArt::RingSection(const strata::Ground& Ground, const genfield::Field& Field, TArray<FVector>& Vertices, TArray<int32>& Triangles,
                            TArray<FVector>& Normals, TArray<FColor>& Colours)
{
    const genfield::Layout& L = Field.layout;
    const double W = L.patchSize * L.patchesX, D = L.patchSize * L.patchesY;
    const double Cx = L.originX + W / 2, Cy = L.originY + D / 2;
    // Beyond the arena floor (100 m square at the origin), out to 300 m: the far hills a rider reads.
    const double Inner = FMath::Max(9000.0, 0.5 * FMath::Max(W, D) + 4000), Outer = 30000, Cell = 1000;
    const strata::Ring R = strata::ring(L, Cx, Cy, Inner, Outer, Cell, [&](double X, double Y) { return Ground.unframed(X, Y); });
    Vertices.Reset();
    Triangles.Reset();
    Normals.Reset();
    Colours.Reset();
    for (int64 J = 0; J + 1 < R.rows; ++J)
        for (int64 I = 0; I + 1 < R.columns; ++I)
        {
            const double H00 = R.at(I, J), H10 = R.at(I + 1, J), H01 = R.at(I, J + 1), H11 = R.at(I + 1, J + 1);
            if (FMath::IsNaN(H00) || FMath::IsNaN(H10) || FMath::IsNaN(H01) || FMath::IsNaN(H11))
                continue;
            const double X0 = R.x0 + double(I) * Cell, Y0 = R.y0 + double(J) * Cell;
            const FVector P00(X0, Y0, H00), P10(X0 + Cell, Y0, H10), P01(X0, Y0 + Cell, H01), P11(X0 + Cell, Y0 + Cell, H11);
            const FVector Tris[2][3] = {{P00, P11, P10}, {P00, P01, P11}};
            for (const auto& T : Tris)
            {
                FVector A = T[0], B = T[1], C = T[2];
                FVector N = FVector::CrossProduct(B - C, A - C);
                if (N.Z < 0)
                    Swap(B, C), N = -N;
                N.Normalize();
                const FVector Mid = (A + B + C) / 3;
                genfield::Sample S;
                Ground.weights(Mid.X, Mid.Y, S);
                S.path = 0, S.exclusion = 0;
                genfield::Rgb Colour = genfield::surfaceColour(S, N.Z);
                Ground.paint(Mid.X, Mid.Y, S, N.Z, Colour);
                for (const FVector& P : {A, B, C})
                {
                    Triangles.Add(Vertices.Num());
                    Vertices.Add(P);
                    Normals.Add(N);
                    Colours.Add(FColor(Colour.r, Colour.g, Colour.b, 0));
                }
            }
        }
}

// ---------------------------------------------------------------------------------------------

AStrataSite::AStrataSite()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = false;
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
    RootComponent->SetMobility(EComponentMobility::Static);
}

void AStrataSite::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(AStrataSite, Rock, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AStrataSite, Salt, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AStrataSite, bFault, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AStrataSite, Throw, COND_InitialOnly);
    DOREPLIFETIME(AStrataSite, ServerDigest);
    DOREPLIFETIME(AStrataSite, ServerCoverDigest);
}

AStrataSite* AStrataSite::Find(const UWorld* World)
{
    if (!World)
        return nullptr;
    TActorIterator<AStrataSite> It(const_cast<UWorld*>(World));
    return It ? *It : nullptr;
}

void AStrataSite::Configure(const StrataArt::FRequest& Request)
{
    Rock = Request.Rock;
    Salt = Request.Salt;
    bFault = Request.bFault;
    Throw = Request.Throw;
}

void AStrataSite::BeginPlay()
{
    Super::BeginPlay();
    Hand(); // The server, and a client whose initial properties arrived before BeginPlay.
}

void AStrataSite::OnRep_Request()
{
    if (HasActorBegunPlay())
        Hand();
}

void AStrataSite::OnRep_Digest()
{
    if (UStrataFeature* Feature = GetWorld() ? GetWorld()->GetSubsystem<UStrataFeature>() : nullptr)
        Feature->ServerDigestArrived(ServerDigest);
}

void AStrataSite::OnRep_CoverDigest()
{
    CompareCover();
}

void AStrataSite::CompareCover() const
{
    if (!HasAuthority() && bCovered && ServerCoverDigest != 0 && CoverDigest != ServerCoverDigest)
        UE_LOG(LogTemp, Error, TEXT("Strata cover desync: this client built solids %016llx, the server %016llx"), CoverDigest, ServerCoverDigest);
}

void AStrataSite::Hand()
{
    UStrataFeature* Feature = GetWorld() ? GetWorld()->GetSubsystem<UStrataFeature>() : nullptr;
    if (!Feature)
    {
        UE_LOG(LogTemp, Warning, TEXT("Strata site arrived, but this peer lacks -PastureFeatures=Strata"));
        return;
    }
    StrataArt::FRequest Request;
    Request.Rock = Rock, Request.Salt = Salt, Request.bFault = bFault, Request.Throw = Throw;
    Feature->SetRequest(Request);
    if (ServerDigest != 0)
        Feature->ServerDigestArrived(ServerDigest);
}

void AStrataSite::BuildCover(const genfield::Field& Field, const strata::Ground& Ground)
{
    // Free the stable names before destroying, so a rebuild can reuse them.
    auto Retire = [](UActorComponent* Old) {
        Old->Rename(nullptr, nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
        Old->DestroyComponent();
    };
    for (UShapeComponent* Shape : Solids)
        if (Shape)
            Retire(Shape);
    for (UInstancedStaticMeshComponent* Batch : Batches)
        if (Batch)
            Retire(Batch);
    Solids.Reset();
    Batches.Reset();
    const strata::StonePreset Preset = strata::stonePreset(Ground.history().rock, Ground.design());
    std::vector<strata::PatchCover> Covers;
    for (int32 J = 0; J < Field.layout.patchesY; ++J)
        for (int32 I = 0; I < Field.layout.patchesX; ++I)
        {
            Covers.push_back(strata::cover(Field, Ground, Preset, {I, J}));
            if (!Covers.back().ok())
            {
                UE_LOG(LogTemp, Error, TEXT("Strata cover refused: %s"), UTF8_TO_TCHAR(Covers.back().error.c_str()));
                Covers.pop_back();
            }
        }
    CoverDigest = strata::solidDigest(Covers);
    // Collision on every peer, server included, from footprints alone, named from stable ids.
    auto AddSolid = [&](UShapeComponent* Shape, const FTransform& At) {
        RockCoverArt::ConfigureSolid(*Shape);
        Shape->SetWorldTransform(At);
        Shape->SetupAttachment(GetRootComponent());
        Shape->SetNetAddressable();
        Shape->RegisterComponent();
        Solids.Add(Shape);
    };
    int32 Outcrops = 0, Loose = 0;
    for (const strata::PatchCover& C : Covers)
    {
        for (const strata::Outcrop& O : C.outcrops)
        {
            FVector Extent;
            const FTransform At = StrataArt::OutcropCollision(O, Extent);
            auto* Box = NewObject<UBoxComponent>(this, FName(*FString::Printf(TEXT("Strata_%016llx"), static_cast<unsigned long long>(O.id))));
            Box->SetBoxExtent(Extent, false);
            AddSolid(Box, At);
            ++Outcrops;
        }
        for (const strata::Piece& P : C.pieces)
        {
            if (!P.solid)
            {
                ++Loose;
                continue;
            }
            const FName Name(*FString::Printf(TEXT("Strata_%016llx"), static_cast<unsigned long long>(P.id)));
            const biome::Body& B = P.body;
            UShapeComponent* Shape = nullptr;
            if (B.kind == biome::Body::Box)
            {
                auto* Box = NewObject<UBoxComponent>(this, Name);
                Box->SetBoxExtent(FVector(B.ex, B.ey, B.ez), false);
                Shape = Box;
            }
            else
            {
                auto* Sphere = NewObject<USphereComponent>(this, Name);
                Sphere->SetSphereRadius(float(B.ex), false);
                Shape = Sphere;
            }
            AddSolid(Shape, FTransform(FRotator(0, B.yaw, 0), FVector(B.x, B.y, B.z)));
        }
    }
    // Rendering peers draw every stone, one instanced batch per mesh, and the distant ring.
    int32 Fallbacks = 0, MineralSigns = 0, FossilSigns = 0;
    if (FApp::CanEverRender() && GetNetMode() != NM_DedicatedServer)
    {
        UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
        UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
        UMaterialInterface* Basic = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
        TMap<FString, UStaticMesh*> Imported;
        TMap<FString, UInstancedStaticMeshComponent*> ByKey;
        auto Draw = [&](const rocks::Stone& Named, bool bRound, const FTransform& At, const rocks::Size& Modelled, const strata::Look& Look) {
            const FString Path = RockCoverArt::MeshPath(Named);
            if (!Imported.Contains(Path))
                Imported.Add(Path, LoadObject<UStaticMesh>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet));
            UStaticMesh* Mesh = Imported.FindRef(Path);
            FTransform T = At;
            FString Key = Path;
            if (!Mesh)
            {
                // Until RockCover's meshes are imported: engine shapes, centred, 100 cm, tinted per look.
                Mesh = bRound ? Sphere : Cube;
                const FVector S = At.GetScale3D();
                T.SetScale3D(FVector(S.X * Modelled.x, S.Y * Modelled.y, S.Z * Modelled.z) / 100);
                T.AddToTranslation(FVector(0, 0, S.Z * Modelled.z / 2));
                Key = FString::Printf(TEXT("%s-%02x%02x%02x"), bRound ? TEXT("Sphere") : TEXT("Cube"), Look.tint.r >> 4 << 4, Look.tint.g >> 4 << 4,
                                      Look.tint.b >> 4 << 4);
                ++Fallbacks;
            }
            UInstancedStaticMeshComponent*& Batch = ByKey.FindOrAdd(Key);
            if (!Batch)
            {
                Batch = NewObject<UInstancedStaticMeshComponent>(this);
                Batch->SetupAttachment(GetRootComponent());
                Batch->SetStaticMesh(Mesh);
                RockCoverArt::ConfigureBatch(*Batch);
                if (Mesh == Sphere || Mesh == Cube)
                    if (auto* Tint = UMaterialInstanceDynamic::Create(Basic, this))
                    {
                        // Undo Paint encoding for a linear colour.
                        auto Lin = [](uint8 C) { return FMath::Pow(float(C) / 255.f, 2.2f / 1.42f); };
                        Tint->SetVectorParameterValue(TEXT("Color"), FLinearColor(Lin(Look.tint.r), Lin(Look.tint.g), Lin(Look.tint.b)));
                        Batch->SetMaterial(0, Tint);
                    }
                Batch->RegisterComponent();
                Batches.Add(Batch);
            }
            Batch->AddInstance(T, true);
        };
        // Two batches of shallow, non-colliding symbols. These indicate only
        // concentration in the sampled top of the core: they are illustrative,
        // not reconstructed specimens or identified minerals.
        UInstancedStaticMeshComponent* SignBatches[2] = {nullptr, nullptr};
        auto Sign = [&](int32 Kind, const FVector& Position, const FVector& Size, double Yaw) {
            if (!Cube || !Basic)
                return;
            UInstancedStaticMeshComponent*& Batch = SignBatches[Kind];
            if (!Batch)
            {
                Batch = NewObject<UInstancedStaticMeshComponent>(this);
                Batch->SetupAttachment(GetRootComponent());
                Batch->SetStaticMesh(Cube);
                RockCoverArt::ConfigureBatch(*Batch);
                Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Batch->SetCastShadow(false);
                if (auto* Tint = UMaterialInstanceDynamic::Create(Basic, this))
                {
                    Tint->SetVectorParameterValue(TEXT("Color"), Kind == 0 ? FLinearColor(.38f, .30f, .20f) : FLinearColor(.72f, .65f, .49f));
                    Batch->SetMaterial(0, Tint);
                }
                Batch->RegisterComponent();
                Batches.Add(Batch);
            }
            Batch->AddInstance(FTransform(FRotator(0, Yaw, 0), Position, Size / 100), true);
        };
        const UStrataFeature* Feature = GetWorld() ? GetWorld()->GetSubsystem<UStrataFeature>() : nullptr;
        for (const strata::PatchCover& C : Covers)
        {
            for (const strata::Outcrop& O : C.outcrops)
            {
                const bool bBlock = O.look.section == strata::Section::Blocky || O.look.section == strata::Section::Rounded ||
                                    O.look.section == strata::Section::Waterworn;
                const rocks::Shape Shape = bBlock ? rocks::Boulder : rocks::Ledge;
                Draw(StrataArt::MeshStone(Shape, O.look), false, StrataArt::OutcropVisual(O), rocks::kModelled[Shape], O.look);
                strata::core::Sample Surface;
                if (Feature && Feature->SampleCoreAt(FVector(O.x, O.y, O.z), 0, true, Surface))
                {
                    const auto Marks = strata::core::outcropMarks(Surface, Ground.at(O.x, O.y).exposure, O.x, O.y, O.z, O.height,
                                                                  O.halfLength, O.halfWidth, O.yaw);
                    for (const strata::core::Mark& Mark : Marks)
                    {
                        Sign(Mark.kind, FVector(Mark.x, Mark.y, Mark.z), FVector(Mark.length, Mark.width, Mark.height), Mark.yaw);
                        if (Mark.kind == 0)
                            ++MineralSigns;
                        else if (Mark.kind == 1)
                            ++FossilSigns;
                    }
                }
            }
            for (const strata::Piece& P : C.pieces)
            {
                FVector Scale(P.at.scale[0], P.at.scale[1], P.at.scale[2]);
                // Loose plates and chips lie flatter; decorative, so the look may change the shape.
                if (!P.solid && P.look.section == strata::Section::Platy)
                    Scale.Z *= 0.6;
                const FTransform At(FRotator(P.look.pitch, P.at.yaw, P.look.roll), FVector(P.at.x, P.at.y, P.at.z), Scale);
                Draw(StrataArt::MeshStone(P.shape, P.look), P.shape == rocks::Boulder || P.shape == rocks::Pebble || P.shape == rocks::Cobble, At,
                     rocks::kModelled[P.shape], P.look);
            }
        }
        if (!Skyline)
        {
            Skyline = NewObject<UProceduralMeshComponent>(this, TEXT("StrataSkyline"));
            Skyline->SetupAttachment(GetRootComponent());
            Skyline->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Skyline->SetCastShadow(false);
            Skyline->RegisterComponent();
        }
        TArray<FVector> Vertices, Normals;
        TArray<int32> Triangles;
        TArray<FColor> Colours;
        StrataArt::RingSection(Ground, Field, Vertices, Triangles, Normals, Colours);
        Skyline->ClearAllMeshSections();
        Skyline->CreateMeshSection(0, Vertices, Triangles, Normals, TArray<FVector2D>(), Colours, TArray<FProcMeshTangent>(), false);
        UMaterialInterface* Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Features/PineValley/Paint.Paint"));
        if (!Paint)
            Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"));
        if (Paint)
            Skyline->SetMaterial(0, Paint);
    }
    bCovered = true;
    if (HasAuthority())
        ServerCoverDigest = CoverDigest;
    CompareCover();
    UE_LOG(LogTemp, Display, TEXT("Strata cover %s: %d outcrops, %d solids, %d loose stones, %d batches, %d engine-shape fallbacks, solid digest %016llx"),
           ANSI_TO_TCHAR(strata::rockName(Ground.history().rock)), Outcrops, Solids.Num(), Loose, Batches.Num(), Fallbacks, CoverDigest);
    if (MineralSigns || FossilSigns)
        UE_LOG(LogTemp, Display, TEXT("Strata: %d illustrative mineral marks, %d illustrative fossil-density marks; no species are identified"),
               MineralSigns, FossilSigns);
}

// ---------------------------------------------------------------------------------------------

void UStrataFeature::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    // PlanetGround and StreamFord first, so their sources are in place for this one to wrap.
    FString List;
    FParse::Value(FCommandLine::Get(), TEXT("PastureFeatures="), List, false);
    if (IsListed(List, TEXT("PlanetGround")))
        Collection.InitializeDependency<UPlanetGroundFeature>();
    // StreamFord too, so it never wraps Strata (it would read this ground as PlanetGround's framing).
    if (IsListed(List, TEXT("StreamFord")))
        Collection.InitializeDependency<UStreamFordFeature>();
    if (UGenerationFieldFeature* Field = Collection.InitializeDependency<UGenerationFieldFeature>())
    {
        Previous = Field->GetSource();
        Field->SetSource([this](genfield::Field& Next) { return Fill(Next); });
    }
    else
        UE_LOG(LogTemp, Warning, TEXT("Strata needs -PastureFeatures=GenerationField as well"));
}

void UStrataFeature::Deinitialize()
{
    if (UGenerationFieldFeature* Field = GetWorld() ? GetWorld()->GetSubsystem<UGenerationFieldFeature>() : nullptr)
        Field->SetSource(Previous);
    Previous = {};
    CoreSnapshot = {};
    Super::Deinitialize();
}

void UStrataFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    bServer = World.GetNetMode() != NM_Client;
    if (!bServer)
        return;
    FActorSpawnParameters Params;
    Params.bDeferConstruction = true;
    auto* Spawned = World.SpawnActor<AStrataSite>(AStrataSite::StaticClass(), FTransform::Identity, Params);
    if (!Spawned)
    {
        UE_LOG(LogTemp, Error, TEXT("Strata could not spawn its site"));
        return;
    }
    Spawned->Configure(StrataArt::FromCommandLine(FCommandLine::Get()));
    Site = Spawned;
    Spawned->FinishSpawning(FTransform::Identity);
}

void UStrataFeature::SetRequest(const StrataArt::FRequest& InRequest)
{
    Request = InRequest;
    bHasRequest = true;
    Built.reset();
    CoreSnapshot = {};
    BuiltOn = nullptr;
    bApplied = false;
    if (AGenerationField* Field = AGenerationField::Find(GetWorld()))
        Field->Refresh();
}

bool UStrataFeature::Fill(genfield::Field& Next)
{
    if (!bHasRequest)
        return false; // Wait for the site.
    if (Previous && !Previous(Next))
        return false; // Wait for the wrapped source, such as a planet snapshot.
    const TArray<double> Layout = GenerationFieldMesh::PackLayout(Next.layout);
    const FIntPoint Patches(Next.layout.patchesX, Next.layout.patchesY);
    if (Built && BuiltOn == Next.ground.get() && BuiltLayout == Layout && BuiltSeed == Next.seed && BuiltPatches == Patches)
    {
        Next.ground = Built;
        return true;
    }
    // On planet ground, read the history under the arena framing. Only PlanetGround's own framing
    // can be read this way; a ground another slice has already wrapped (StreamFord) cannot.
    const planetground::Snapshot* Snap = nullptr;
    int32 Face = 0;
    double Dx = 0, Dy = 0;
    const UPlanetGroundFeature* Planet = GetWorld() ? GetWorld()->GetSubsystem<UPlanetGroundFeature>() : nullptr;
    const bool bWrapped = GetWorld() && GetWorld()->GetSubsystem<UStreamFordFeature>() != nullptr;
    if (Planet && Planet->IsReady() && Next.ground && !Request.bFault)
    {
        if (bWrapped)
        {
            UE_LOG(LogTemp, Warning, TEXT("Strata: the planet ground is already wrapped by StreamFord; using an authored history"));
        }
        else
        {
            const auto& Framed = static_cast<const planetground::ArenaGround&>(*Next.ground);
            Snap = &Planet->GetSnapshot();
            Face = Planet->GetAnchor().face;
            Dx = Framed.planetX(0), Dy = Framed.planetY(0);
        }
    }
    CoreSnapshot = Snap ? *Snap : planetground::Snapshot{};
    CoreFace = Face;
    const strata::History H = StrataArt::HistoryFor(Next, Request, Snap, Face, Next.layout.originX + Dx, Next.layout.originY + Dy);
    const strata::Design D = StrataArt::DesignFor(H, Next.layout, Request);
    const genfield::Field Wrapped = strata::wrap(Next, H, D, Dx, Dy, true);
    BuiltOn = Next.ground.get();
    BuiltLayout = Layout;
    BuiltSeed = Next.seed;
    BuiltPatches = Patches;
    Built = std::static_pointer_cast<const strata::Ground>(Wrapped.ground);
    Next.ground = Built;
    bApplied = false;
    UE_LOG(LogTemp, Display, TEXT("Strata history: %s rock, %s boundary %.0f km, convergence %.2f, uplift %.2f, erosion %.2f, strike %.0f, dip %.0f%s"),
           ANSI_TO_TCHAR(strata::rockName(H.rock)), ANSI_TO_TCHAR(strata::boundaryName(H.boundary)), H.boundaryKm, H.convergence, H.uplift, H.erosion,
           H.strike, H.dip, Snap ? TEXT(" (planet)") : Request.bFault ? TEXT(" (fault scene)") : TEXT(" (authored)"));
    if (AGenerationField* Field = AGenerationField::Find(GetWorld()); Field && !bApplyQueued)
    {
        bApplyQueued = true;
        if (Field->IsBuilt())
        {
            // Fill runs inside the field's rebuild, before it drops the old build, so WhenBuilt would
            // fire now against the old ground. Ask again on the next tick, once the rebuild is done.
            TWeakObjectPtr<UStrataFeature> WeakThis(this);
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

void UStrataFeature::Applied(AGenerationField& Field)
{
    bApplyQueued = false;
    if (!Built || Field.Definition().ground != Built)
        return; // Replaced since.
    bApplied = true;
    const genfield::Field& Def = Field.Definition();
    LocalDigest = strata::digest(Built->history(), Built->design(), genfield::build(Def, genfield::fixtureRegion(Def)));
    const genfield::Layout& L = Def.layout;
    const strata::Point Centre = Built->at(L.originX + L.patchSize * L.patchesX / 2, L.originY + L.patchSize * L.patchesY / 2);
    UE_LOG(LogTemp, Display, TEXT("Strata built on %s: %s at the centre on %s (%s), exposure %.2f, digest %016llx"), bServer ? TEXT("server") : TEXT("client"),
           ANSI_TO_TCHAR(strata::landformName(Centre.landform)), ANSI_TO_TCHAR(strata::substrateName(Centre.substrate)),
           ANSI_TO_TCHAR(strata::finishName(Centre.finish)), Centre.exposure, LocalDigest);
    if (!Site)
        Site = AStrataSite::Find(GetWorld());
    if (bServer && Site)
        Site->SetServerDigest(LocalDigest);
    Compare();
    if (Site)
        Site->BuildCover(Def, *Built);
}

void UStrataFeature::ServerDigestArrived(uint64 Digest)
{
    ServerDigest = Digest;
    Compare();
}

void UStrataFeature::Compare()
{
    if (bServer || ServerDigest == 0 || !bApplied)
        return;
    if (LocalDigest != ServerDigest)
        UE_LOG(LogTemp, Error, TEXT("Strata desync: this client built %016llx, the server %016llx"), LocalDigest, ServerDigest);
}

strata::Point UStrataFeature::SampleAt(const FVector& World) const
{
    const strata::Ground* G = GetGround();
    return G ? G->at(World.X, World.Y) : strata::Point();
}

// The snapshot and framing come from the same build that produced the displayed ground.
bool UStrataFeature::SampleCoreAt(const FVector& World, double DepthMetres, bool bCutFace, strata::core::Sample& Out) const
{
    const strata::Ground* Ground = GetGround();
    if (!Ground || !CoreSnapshot.world || !std::isfinite(DepthMetres) || DepthMetres < 0)
        return false;
    const auto& Frame = Ground->framing();
    const double Scale = planetground::cmPerFaceUnit({});
    const planet::V Direction = planet::cube(CoreFace, (World.X + Frame.dx) / Scale, (World.Y + Frame.dy) / Scale);
    Out = strata::core::Column(*CoreSnapshot.world, Direction).at(DepthMetres, bCutFace);
    return true;
}

namespace
{
// Like PlanetGround.Readout, this is local, read-only and does not change the
// shared simulation. Coordinates, when supplied, are world-space centimetres.
FAutoConsoleCommandWithWorldAndArgs GStrataCoreReadout(
    TEXT("Strata.Core"), TEXT("Logs a rock core below your horse or at world coordinates X Y."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
        const UStrataFeature* Feature = World ? World->GetSubsystem<UStrataFeature>() : nullptr;
        if (!Feature || (Args.Num() != 0 && Args.Num() != 2))
        {
            UE_LOG(LogTemp, Display, TEXT("Strata.Core: use Strata.Core [X Y] with Strata enabled"));
            return;
        }
        FVector At = FVector::ZeroVector;
        if (Args.Num() == 2)
        {
            if (!Args[0].IsNumeric() || !Args[1].IsNumeric())
            {
                UE_LOG(LogTemp, Display, TEXT("Strata.Core: X and Y must be numbers in centimetres"));
                return;
            }
            At.X = FCString::Atod(*Args[0]);
            At.Y = FCString::Atod(*Args[1]);
            if (!FMath::IsFinite(At.X) || !FMath::IsFinite(At.Y))
            {
                UE_LOG(LogTemp, Display, TEXT("Strata.Core: X and Y must be finite"));
                return;
            }
        }
        else
        {
            const APlayerController* Player = World->GetFirstPlayerController();
            if (!Player || !Player->GetPawn())
            {
                UE_LOG(LogTemp, Display, TEXT("Strata.Core: no local horse; provide X Y"));
                return;
            }
            At = Player->GetPawn()->GetActorLocation();
        }
        constexpr double Depths[] = {0, 10, 25, 50, 100, 120, 200, 800, 2200};
        strata::core::Sample Sample;
        if (!Feature->SampleCoreAt(At, 0, true, Sample))
        {
            UE_LOG(LogTemp, Display, TEXT("Strata.Core: no planet-backed core available at this field"));
            return;
        }
        UE_LOG(LogTemp, Display, TEXT("Strata.Core at %.0f %.0f cm; depth below surface in metres"), At.X, At.Y);
        UE_LOG(LogTemp, Display, TEXT("Ore and fossils are concentrations only; surface symbols are illustrative, with no mineral species or ancestor identified."));
        for (double Depth : Depths)
        {
            if (!Feature->SampleCoreAt(At, Depth, true, Sample))
                break;
            const planet::Stratum& Material = Sample.material;
            UE_LOG(LogTemp, Display, TEXT("  %.0f m: %s, ore %.4f, fossil density %.4f%s%s"), Depth,
                   UTF8_TO_TCHAR(Material.rock.data()), Material.ore, Material.fossils,
                   Material.voidSpace ? TEXT(", void") : TEXT(""), Material.saturated ? TEXT(", saturated") : TEXT(""));
        }
    }));
} // namespace
