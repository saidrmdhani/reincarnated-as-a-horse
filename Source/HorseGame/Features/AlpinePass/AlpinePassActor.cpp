#include "Features/AlpinePass/AlpinePassActor.h"

#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/BiomeRecipes/BiomeRecipesActor.h"
#include "Features/MeadowVista/MeadowVistaActor.h"
#include "Features/RockCover/RockCoverActor.h"
#include "Features/Succession/SuccessionActor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "ProceduralMeshComponent.h"

namespace
{
FString AlpineText(const std::string& Text) { return UTF8_TO_TCHAR(Text.c_str()); }

UStaticMesh* AlpineLoadMesh(const FString& Path) { return LoadObject<UStaticMesh>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet); }

UMaterialInterface* AlpinePaint()
{
    // Pine Valley's matte vertex-colour material, with an engine fallback for stripped builds.
    UMaterialInterface* Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Features/PineValley/Paint.Paint"), nullptr, LOAD_NoWarn | LOAD_Quiet);
    return Paint ? Paint
                 : LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"), nullptr,
                                                  LOAD_NoWarn | LOAD_Quiet);
}

// Flat-shaded triangles to a mesh section. Unreal faces (P1 - P2) x (P0 - P2).
void AlpineSection(const alpine::Mesh& M, TArray<FVector>& V, TArray<int32>& T, TArray<FVector>& N, TArray<FColor>& C, size_t First = 0,
                   size_t Count = SIZE_MAX)
{
    V.Reset(), T.Reset(), N.Reset(), C.Reset();
    const size_t End = std::min(M.triangles(), Count == SIZE_MAX ? SIZE_MAX : First + Count);
    for (size_t K = First; K < End; ++K)
    {
        const FVector P0(M.positions[K * 3].x, M.positions[K * 3].y, M.positions[K * 3].z);
        const FVector P1(M.positions[K * 3 + 1].x, M.positions[K * 3 + 1].y, M.positions[K * 3 + 1].z);
        const FVector P2(M.positions[K * 3 + 2].x, M.positions[K * 3 + 2].y, M.positions[K * 3 + 2].z);
        const FVector Normal = FVector::CrossProduct(P1 - P2, P0 - P2).GetSafeNormal();
        const genfield::Rgb& Rgb = M.colours[K];
        for (const FVector& P : {P0, P1, P2})
        {
            T.Add(V.Add(P));
            N.Add(Normal);
            C.Add(FColor(Rgb.r, Rgb.g, Rgb.b, 0));
        }
    }
}

// A box as twelve flat triangles, the exact shape of its collision.
void AlpineBoxTriangles(alpine::Mesh& M, const alpine::Solid& S, genfield::Rgb Side, genfield::Rgb Top)
{
    const double R = S.yaw * genfield::dm::kPi / 180, Cs = genfield::dm::cos(R), Sn = genfield::dm::sin(R);
    auto At = [&](double X, double Y, double Z) { return alpine::Point{S.x + X * Cs - Y * Sn, S.y + X * Sn + Y * Cs, S.z + Z}; };
    alpine::Point P[8];
    for (int I = 0; I < 8; ++I)
        P[I] = At(I & 1 ? S.hx : -S.hx, I & 2 ? S.hy : -S.hy, I & 4 ? S.hz : -S.hz);
    // Faces as quads (outward, counter-clockwise from outside in a right-handed view).
    const int Quads[6][4] = {{4, 5, 7, 6}, {0, 2, 3, 1}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
    for (int F = 0; F < 6; ++F)
    {
        const genfield::Rgb Colour = F == 0 ? Top : Side;
        const alpine::Point& A = P[Quads[F][0]];
        const alpine::Point& B = P[Quads[F][1]];
        const alpine::Point& C = P[Quads[F][2]];
        const alpine::Point& D = P[Quads[F][3]];
        // Unreal's left-handed facing: reverse the right-handed order.
        for (const alpine::Point& Q : {A, C, B, A, D, C})
            M.positions.push_back(Q);
        M.colours.push_back(Colour), M.colours.push_back(Colour);
        M.kinds.push_back(alpine::Kind::Count), M.kinds.push_back(alpine::Kind::Count);
    }
}

genfield::Rgb AlpineSolidColour(alpine::SolidKind K, bool bTop)
{
    switch (K)
    {
    case alpine::SolidKind::Serac: return genfield::detail::hex(bTop ? 0xE6F4FB : 0x9FD2E8);
    case alpine::SolidKind::CrevasseLip: return genfield::detail::hex(bTop ? 0xDCEFF8 : 0x5C9DBD);
    case alpine::SolidKind::BlueIceBlock: return genfield::detail::hex(bTop ? 0xBFE6F6 : 0x3F9AC8);
    default: return genfield::detail::hex(bTop ? 0xF2FAFE : 0xB7DDEE);
    }
}

FAlpineBuilt AlpineBuild(std::shared_ptr<const alpine::Transect> Transect, AlpinePassArt::FStart Start, int32 Low, int32 High, alpine::Ledger Ledger,
                         succession::Registry Shared)
{
    FAlpineBuilt Out;
    if (!Transect)
    {
        const planetground::Snapshot Snap = planetground::simulate(Start.Seed, Start.Depth, Start.Step);
        Transect = std::make_shared<const alpine::Transect>(alpine::planetTransect(*Snap.world, Low, High, Start.History));
    }
    Out.Transect = Transect;
    Out.LedgerDigest = Ledger.digest();
    if (!Transect->ok())
        return Out.Error = AlpineText(Transect->error), Out;
    auto Pass = std::make_shared<const alpine::Pass>(*Transect, Ledger);
    if (!Pass->ok())
        return Out.Error = AlpineText(Pass->error()), Out;
    Out.Pass = Pass;
    for (int T = 0; T < int(Pass->layout().cells.size()); ++T)
        Out.Tiles.push_back(alpine::buildTile(*Pass, T));
    const genfield::Field Field = alpine::fieldOf(Pass);
    Out.Rocks = alpine::planRocks(*Pass, Field);
    Out.Woods = alpine::growWoods(Pass, Field, Shared);
    Out.Decos = alpine::decorations(*Pass, Field);
    if (!Out.Rocks.ok())
        Out.Error = AlpineText(Out.Rocks.error);
    else if (!Out.Woods.error.empty())
        Out.Error = AlpineText(Out.Woods.error);
    return Out;
}
} // namespace

AlpinePassArt::FStart AlpinePassArt::FromCommandLine(const TCHAR* CommandLine)
{
    FStart S;
    FParse::Value(CommandLine, TEXT("PlanetSeed="), S.Seed);
    FParse::Value(CommandLine, TEXT("PlanetDepth="), S.Depth);
    FParse::Value(CommandLine, TEXT("PlanetStep="), S.Step);
    FParse::Value(CommandLine, TEXT("AlpineHistory="), S.History);
    S.Depth = FMath::Clamp(S.Depth, 1, 6);
    S.Step = FMath::Clamp(S.Step, 61, 20000);
    S.History = FMath::Clamp(S.History, 8, 4000);
    return S;
}

void AlpinePassArt::RegisterWithSuccession()
{
    static bool bDone = false;
    if (bDone)
        return;
    bDone = true;
    alpine::registerWith(SuccessionArt::Registry());
}

// ---------------------------------------------------------------------------------------------

AAlpinePass::AAlpinePass()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickInterval = 0.1f;
    USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
    Root->SetMobility(EComponentMobility::Static);
    SetRootComponent(Root);
}

void AAlpinePass::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AAlpinePass, Seed);
    DOREPLIFETIME(AAlpinePass, Depth);
    DOREPLIFETIME(AAlpinePass, Step);
    DOREPLIFETIME(AAlpinePass, History);
    DOREPLIFETIME(AAlpinePass, LowCell);
    DOREPLIFETIME(AAlpinePass, HighCell);
    DOREPLIFETIME(AAlpinePass, Spells);
    DOREPLIFETIME(AAlpinePass, ServerLedger);
    DOREPLIFETIME(AAlpinePass, ServerDigest);
    DOREPLIFETIME(AAlpinePass, ServerDigestLedger);
    DOREPLIFETIME(AAlpinePass, ServerResidual);
    DOREPLIFETIME(AAlpinePass, Refusals);
}

AAlpinePass* AAlpinePass::Find(const UWorld* World)
{
    if (!World)
        return nullptr;
    TActorIterator<AAlpinePass> It(const_cast<UWorld*>(World));
    return It ? *It : nullptr;
}

void AAlpinePass::Configure(const AlpinePassArt::FStart& Start)
{
    Seed = int32(Start.Seed), Depth = Start.Depth, Step = Start.Step, History = Start.History;
}

alpine::Ledger AAlpinePass::CurrentLedger() const
{
    alpine::Ledger L;
    for (const FAlpineSpellRep& S : Spells)
        L.events.push_back({alpine::Spell(S.Kind), S.Steps, S.Delta});
    return L;
}

void AAlpinePass::BeginPlay()
{
    Super::BeginPlay();
    if (!HasAuthority())
        return;
    // The server picks the site once, before the actor's first replication, as PlanetGround does.
    const planetground::Snapshot Snap = planetground::simulate(uint32(Seed), Depth, Step);
    const alpine::Site Site = alpine::passSite(*Snap.world);
    if (!Site.ok())
    {
        SiteError = AlpineText(Site.error);
        UE_LOG(LogTemp, Error, TEXT("AlpinePass: %s; no pass is built"), *SiteError);
        return;
    }
    LowCell = Site.low, HighCell = Site.high;
    Transect = std::make_shared<const alpine::Transect>(alpine::planetTransect(*Snap.world, LowCell, HighCell, History));
    ServerLedger = CurrentLedger().digest();
    UE_LOG(LogTemp, Display, TEXT("AlpinePass site: seed %d step %d, forest cell %d to iced cell %d, %d steps of history"), Seed, Step, LowCell, HighCell,
           History);
    StartBuild();
}

void AAlpinePass::StartBuild()
{
    if (Pending || LowCell < 0 || HighCell < 0 || Depth <= 0)
        return;
    const alpine::Ledger Ledger = CurrentLedger();
    AlpinePassArt::FStart Start;
    Start.Seed = uint32(Seed), Start.Depth = Depth, Start.Step = Step, Start.History = History;
    FPending Next;
    Next.Ledger = Ledger.digest();
    Next.Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [T = Transect, Start, L = LowCell, H = HighCell, Ledger, Shared = SuccessionArt::Registry()] {
        return AlpineBuild(T, Start, L, H, Ledger, Shared);
    });
    Pending = MoveTemp(Next);
}

void AAlpinePass::EndPlay(const EEndPlayReason::Type Reason)
{
    // The backdrop's snow line belongs to this pass: later worlds start from MeadowVista's own.
    if (bSetSnowLine)
        MeadowVistaArt::SetSnowLine(nullptr, {});
    Super::EndPlay(Reason);
}

void AAlpinePass::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (Pending && Pending->Task.IsCompleted())
    {
        FAlpineBuilt Done = MoveTemp(const_cast<FAlpineBuilt&>(Pending->Task.GetResult()));
        Pending.Reset();
        Apply(MoveTemp(Done));
    }
    // Rebuild when the ledger moved on, including the first build on a client.
    if (!Pending && LowCell >= 0 && (!IsBuilt() || Built.LedgerDigest != CurrentLedger().digest()) && SiteError.IsEmpty())
        StartBuild();
}

void AAlpinePass::ClearPieces()
{
    // A rebuild: the old pieces go in the same frame the new ones arrive. Renaming frees each
    // deterministic name for its replacement.
    for (UActorComponent* Old : Pieces)
        if (Old)
        {
            Old->Rename(nullptr, nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
            Old->DestroyComponent();
        }
    Pieces.Reset();
}

UProceduralMeshComponent* AAlpinePass::NewMesh(const FString& Name, bool bCollides)
{
    auto* Mesh = NewObject<UProceduralMeshComponent>(this, FName(*Name));
    Mesh->SetupAttachment(GetRootComponent());
    if (bCollides)
    {
        // Horses stand on it: every peer names it the same and the server's base resolves on clients.
        Mesh->bUseAsyncCooking = false;
        Mesh->bUseComplexAsSimpleCollision = true;
        Mesh->SetCollisionProfileName(TEXT("BlockAll"));
        Mesh->SetMobility(EComponentMobility::Static);
        Mesh->SetNetAddressable();
    }
    else
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->RegisterComponent();
    Pieces.Add(Mesh);
    return Mesh;
}

void AAlpinePass::AddBox(const FString& Name, const FTransform& Where, const FVector& Extent)
{
    auto* Box = NewObject<UBoxComponent>(this, FName(*Name));
    Box->InitBoxExtent(Extent);
    Box->SetMobility(EComponentMobility::Static);
    Box->SetupAttachment(GetRootComponent());
    Box->SetRelativeTransform(Where);
    Box->SetCollisionProfileName(TEXT("BlockAll"));
    Box->SetGenerateOverlapEvents(false);
    Box->CanCharacterStepUpOn = ECB_No;
    Box->SetNetAddressable();
    Box->SetHiddenInGame(true);
    Box->RegisterComponent();
    Pieces.Add(Box);
}

void AAlpinePass::Apply(FAlpineBuilt&& Result)
{
    if (!Result.Transect || !Result.Pass)
    {
        UE_LOG(LogTemp, Error, TEXT("AlpinePass build failed: %s"), *Result.Error);
        Built = MoveTemp(Result);
        SiteError = Built.Error.IsEmpty() ? TEXT("build failed") : Built.Error;
        return;
    }
    if (!Result.Error.IsEmpty())
        UE_LOG(LogTemp, Warning, TEXT("AlpinePass cover: %s"), *Result.Error);
    Transect = Result.Transect;
    ClearPieces();
    Built = MoveTemp(Result);
    const alpine::Pass& P = *Built.Pass;
    const FString Tag = FString::Printf(TEXT("%016llx"), (unsigned long long)Built.LedgerDigest);
    const bool bRenders = GetNetMode() != NM_DedicatedServer && FApp::CanEverRender();
    UMaterialInterface* Paint = bRenders ? AlpinePaint() : nullptr;
    TArray<FVector> V, N;
    TArray<int32> T;
    TArray<FColor> C;
    const TArray<FVector2D> NoUVs;
    const TArray<FProcMeshTangent> NoTangents;

    // Ground: drawn and collided from the same triangles, one component per tile.
    for (const alpine::Tile& Tile : Built.Tiles)
    {
        UProceduralMeshComponent* Ground = NewMesh(FString::Printf(TEXT("AlpineTile_%d_%s"), Tile.index, *Tag), true);
        AlpineSection(Tile.ground, V, T, N, C);
        Ground->CreateMeshSection(0, V, T, N, NoUVs, C, NoTangents, true);
        if (Paint)
            Ground->SetMaterial(0, Paint);
        if (bRenders && Tile.water.triangles())
        {
            UProceduralMeshComponent* Water = NewMesh(FString::Printf(TEXT("AlpineWater_%d_%s"), Tile.index, *Tag), false);
            AlpineSection(Tile.water, V, T, N, C);
            Water->CreateMeshSection(0, V, T, N, NoUVs, C, NoTangents, false);
            Water->SetCastShadow(false);
            if (Paint)
                Water->SetMaterial(0, Paint);
        }
    }

    // Ice solids: one hidden box each for collision, drawn as exactly that box.
    alpine::Mesh IceMesh;
    for (const alpine::Solid& S : P.solids())
    {
        AddBox(FString::Printf(TEXT("AlpineIce_%016llx_%s"), (unsigned long long)S.id, *Tag), FTransform(FRotator(0, S.yaw, 0), FVector(S.x, S.y, S.z)),
               FVector(S.hx, S.hy, S.hz));
        AlpineBoxTriangles(IceMesh, S, AlpineSolidColour(S.kind, false), AlpineSolidColour(S.kind, true));
    }

    // Rocks (#65): imported meshes where they exist, tinted engine shapes until then.
    TMap<FString, UInstancedStaticMeshComponent*> ByMesh;
    UStaticMesh* Cube = bRenders ? AlpineLoadMesh(TEXT("/Engine/BasicShapes/Cube.Cube")) : nullptr;
    UStaticMesh* Sphere = bRenders ? AlpineLoadMesh(TEXT("/Engine/BasicShapes/Sphere.Sphere")) : nullptr;
    UMaterialInterface* Basic = bRenders ? LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"), nullptr,
                                                                          LOAD_NoWarn | LOAD_Quiet)
                                         : nullptr;
    auto Batch = [&](const FString& Key, UStaticMesh* Mesh, const FLinearColor* Tint) {
        UInstancedStaticMeshComponent*& B = ByMesh.FindOrAdd(Key);
        if (!B)
        {
            B = NewObject<UInstancedStaticMeshComponent>(this);
            B->SetupAttachment(GetRootComponent());
            B->SetStaticMesh(Mesh);
            B->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            B->SetCullDistances(4800, 6000);
            if (Tint && Basic)
                if (auto* Dyn = UMaterialInstanceDynamic::Create(Basic, this))
                {
                    Dyn->SetVectorParameterValue(TEXT("Color"), *Tint);
                    B->SetMaterial(0, Dyn);
                }
            B->RegisterComponent();
            Pieces.Add(B);
        }
        return B;
    };
    const FLinearColor StoneTint(0.27f, 0.26f, 0.25f), NeedleTint(0.1f, 0.2f, 0.12f);
    for (const rocks::Stone& S : Built.Rocks.stones)
    {
        if (rocks::collisionOf(S.shape) == rocks::Collision::Solid)
        {
            FVector Extent;
            float Radius = 0;
            const FTransform At = RockCoverArt::CollisionTransform(S, Extent, Radius);
            const FName Name(*FString::Printf(TEXT("AlpineRock_%016llx"), (unsigned long long)S.id));
            UShapeComponent* Shape = nullptr;
            if (Radius > 0)
            {
                auto* Ball = NewObject<USphereComponent>(this, Name);
                Ball->InitSphereRadius(Radius);
                Shape = Ball;
            }
            else
            {
                auto* Box = NewObject<UBoxComponent>(this, Name);
                Box->InitBoxExtent(Extent);
                Shape = Box;
            }
            RockCoverArt::ConfigureSolid(*Shape);
            Shape->SetupAttachment(GetRootComponent());
            Shape->SetRelativeTransform(At);
            Shape->SetNetAddressable();
            Shape->SetHiddenInGame(true);
            Shape->RegisterComponent();
            Pieces.Add(Shape);
        }
        if (!bRenders)
            continue;
        const FString Path = RockCoverArt::MeshPath(S);
        if (UStaticMesh* Mesh = AlpineLoadMesh(Path))
            Batch(Path, Mesh, nullptr)->AddInstance(FTransform(FRotator(0, S.yaw, 0), FVector(S.x, S.y, S.z), FVector(S.scale[0], S.scale[1], S.scale[2])), true);
        else if (Cube && Sphere)
        {
            const rocks::Size M = rocks::kModelled[S.shape];
            FTransform At(FRotator(0, S.yaw, 0), FVector(S.x, S.y, S.z + S.scale[2] * M.z / 2),
                          FVector(S.scale[0] * M.x, S.scale[1] * M.y, S.scale[2] * M.z) / 100);
            const bool bRound = !S.footprint.box;
            Batch(bRound ? TEXT("RockSphere") : TEXT("RockCube"), bRound ? Sphere : Cube, &StoneTint)->AddInstance(At, true);
        }
    }

    // Trees through Succession (#37), drawn with BiomeRecipes' meshes (#68, #66).
    int32 Trees = 0;
    for (const succession::PatchLife& Life : Built.Woods.lives)
    {
        Trees += int32(Life.trees.size());
        for (const biome::Solid& S : Life.solids)
        {
            const biome::Body& B = S.body;
            const FName Name(*FString::Printf(TEXT("AlpineWood_%016llx"), (unsigned long long)S.id));
            UShapeComponent* Shape = nullptr;
            if (B.kind == biome::Body::Box)
            {
                auto* Box = NewObject<UBoxComponent>(this, Name);
                Box->InitBoxExtent(FVector(B.ex, B.ey, B.ez));
                Shape = Box;
            }
            else if (B.kind == biome::Body::Sphere)
            {
                auto* Ball = NewObject<USphereComponent>(this, Name);
                Ball->InitSphereRadius(float(B.ex));
                Shape = Ball;
            }
            else
            {
                auto* Capsule = NewObject<UCapsuleComponent>(this, Name);
                Capsule->InitCapsuleSize(float(B.ex), float(B.ez));
                Shape = Capsule;
            }
            Shape->SetMobility(EComponentMobility::Static);
            Shape->SetupAttachment(GetRootComponent());
            Shape->SetRelativeLocationAndRotation(FVector(B.x, B.y, B.z), FRotator(0, B.yaw, 0));
            Shape->SetCollisionProfileName(TEXT("BlockAll"));
            // As in BiomeRecipes: ledges and boulders block instead of becoming steps; the camera passes trunks and logs.
            if (S.layer == biome::Rocks)
                Shape->CanCharacterStepUpOn = ECB_No;
            else
                Shape->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
            Shape->SetGenerateOverlapEvents(false);
            Shape->SetNetAddressable();
            Shape->SetHiddenInGame(true);
            Shape->RegisterComponent();
            Pieces.Add(Shape);
        }
        if (!bRenders)
            continue;
        for (const succession::Batch& B : Life.batches)
        {
            if (B.items.empty() || B.look != succession::Look::Living)
                continue;
            const FString Path = BiomeRecipesArt::MeshPath(B.asBiome());
            UStaticMesh* Mesh = AlpineLoadMesh(Path);
            const bool bTree = B.layer == biome::Trees;
            if (!Mesh && !bTree)
                continue;
            UInstancedStaticMeshComponent* Into = Mesh ? Batch(Path, Mesh, nullptr) : Batch(TEXT("TreeCone"), AlpineLoadMesh(TEXT("/Engine/BasicShapes/Cone.Cone")), &NeedleTint);
            if (!Into || !Into->GetStaticMesh())
                continue;
            for (const biome::Placed& Q : B.items)
                Into->AddInstance(FTransform(FRotator(0, Q.yaw, 0), FVector(Q.x, Q.y, Q.z), Mesh ? FVector(Q.scale[0], Q.scale[1], Q.scale[2]) : FVector(1.2, 1.2, 4)),
                                  true);
        }
    }

    if (bRenders)
    {
        // The backdrop's peaks take the pass's own snowline in place of MeadowVista's test snow.
        bSetSnowLine = true;
        MeadowVistaArt::SetSnowLine(GetWorld(), [Line = AlpinePassArt::BackdropSnowLine(P.ice().snowline)](double, double, double) { return Line; });
        // Plants, cornices, floes, icicles, rills and cracks, and the ice blocks' own faces.
        alpine::Mesh DecoMesh;
        for (const alpine::DecoItem& D : Built.Decos)
            alpine::appendDeco(DecoMesh, D);
        for (const alpine::Mesh* M : {&DecoMesh, &IceMesh})
            if (M->triangles())
            {
                UProceduralMeshComponent* Deco = NewMesh(FString::Printf(TEXT("AlpineDeco_%d_%s"), M == &IceMesh, *Tag), false);
                AlpineSection(*M, V, T, N, C);
                Deco->CreateMeshSection(0, V, T, N, NoUVs, C, NoTangents, false);
                Deco->SetCastShadow(M == &IceMesh);
                if (Paint)
                    Deco->SetMaterial(0, Paint);
            }
    }

    // What every peer must agree on: the pass, every rock and every tree.
    uint64 Digest = genfield::mix(P.digest() ^ Built.Woods.registry);
    for (const rocks::Stone& S : Built.Rocks.stones)
        Digest = genfield::mix(Digest ^ S.id ^ alpine::detail::bits(S.z));
    for (const succession::PatchLife& Life : Built.Woods.lives)
        for (const succession::Tree& Tr : Life.trees)
            Digest = genfield::mix(Digest ^ Tr.id ^ alpine::detail::bits(Tr.height));
    Local = Digest;
    if (HasAuthority())
    {
        ServerDigest = Local;
        ServerDigestLedger = Built.LedgerDigest;
        ServerResidual = P.ice().water.residual();
        ForceNetUpdate();
    }
    UE_LOG(LogTemp, Display,
           TEXT("AlpinePass built: ledger %s, %d spells, digest %016llx, water residual %.3g, exposed crevasses %d, %d ice solids, %d rocks (%d buried), %d trees, %d "
                "decorations on %s"),
           *Tag, Spells.Num(), (unsigned long long)Local, P.ice().water.residual(), ExposedCrevasses(), int32(P.solids().size()), int32(Built.Rocks.stones.size()),
           int32(Built.Rocks.buried), Trees, int32(Built.Decos.size()), GetNetMode() == NM_Client ? TEXT("client") : TEXT("server"));
}

int32 AAlpinePass::ExposedCrevasses() const
{
    int32 N = 0;
    if (const alpine::Pass* P = GetPass())
        for (const alpine::Crevasse& C : P->crevasses())
            N += C.exposed;
    return N;
}

bool AAlpinePass::SpotAt(const FVector& At, alpine::Spot& Out) const
{
    const alpine::Pass* P = GetPass();
    if (!P || !P->inside(At.X, At.Y))
        return false;
    Out = P->at(At.X, At.Y);
    return true;
}

FString AAlpinePass::Readout(const FVector& At) const
{
    const alpine::Pass* P = GetPass();
    if (!P)
        return SiteError.IsEmpty() ? TEXT("AlpinePass: not built yet") : FString::Printf(TEXT("AlpinePass: %s"), *SiteError);
    const alpine::Ice& I = P->ice();
    FString Out = FString::Printf(TEXT("AlpinePass: %d spells, snowline %.2f, terminus %.2f, water residual %.3g, outflow %.0f, %d exposed crevasses"), Spells.Num(),
                                  I.snowline, I.terminus, I.water.residual(), I.water.outflow, ExposedCrevasses());
    alpine::Spot S;
    if (SpotAt(At, S))
        Out += FString::Printf(TEXT("; here %s (%s), snow %.0f cm, ice %.0f cm, %.1f °C now, %.1f °C summer"), UTF8_TO_TCHAR(alpine::kindName(S.kind)),
                               S.traverse == alpine::Traverse::Walk   ? TEXT("firm")
                               : S.traverse == alpine::Traverse::Weak ? TEXT("weak")
                               : S.traverse == alpine::Traverse::Wade ? TEXT("water")
                                                                      : TEXT("blocked"),
                               S.snow, S.ice, S.temperature, S.summer);
    return Out;
}

bool AAlpinePass::AddSpell(const alpine::Event& Spell, FString& Why)
{
    if (!HasAuthority())
        return Why = TEXT("only the server changes the pass"), false;
    if (!SiteError.IsEmpty() || LowCell < 0)
        return ++Refusals, Why = TEXT("the pass has no site"), false;
    if (const std::string R = alpine::refuse(CurrentLedger(), Spell); !R.empty())
        return ++Refusals, Why = AlpineText(R), false;
    Spells.Add({uint8(Spell.kind), Spell.steps, Spell.delta});
    ServerLedger = CurrentLedger().digest();
    ForceNetUpdate();
    UE_LOG(LogTemp, Display, TEXT("AlpinePass spell accepted: %s %d steps %.1f °C, ledger %016llx"), Spell.kind == alpine::Spell::Thaw ? TEXT("thaw") : TEXT("advance"),
           Spell.steps, Spell.delta, (unsigned long long)ServerLedger);
    return true;
}

// ---------------------------------------------------------------------------------------------

UAlpinePassRider::UAlpinePassRider() { SetIsReplicatedByDefault(true); }

void UAlpinePassRider::RequestSpell(uint8 Kind, int32 Steps, double Delta) { ServerSpell(Kind, Steps, Delta); }

void UAlpinePassRider::ServerSpell_Implementation(uint8 Kind, int32 Steps, double Delta)
{
    FString Why;
    bool bOk = false;
    AAlpinePass* Pass = AAlpinePass::Find(GetWorld());
    const double Now = GetWorld()->GetTimeSeconds();
    if (!Pass)
        Why = TEXT("there is no pass");
    else if (Now - LastSpell < AlpinePassArt::SpellCooldown)
    {
        Why = TEXT("one spell every 3 s");
        Pass->CountRefusal();
    }
    else if (Kind >= uint8(alpine::Spell::Count))
    {
        Why = TEXT("unknown spell");
        Pass->CountRefusal();
    }
    else
    {
        bOk = Pass->AddSpell({alpine::Spell(Kind), Steps, Delta}, Why);
        if (bOk)
            LastSpell = Now;
    }
    if (Pass)
        Pass->ForceNetUpdate();
    ClientAnswer(bOk, bOk ? TEXT("accepted") : Why);
}

void UAlpinePassRider::ClientAnswer_Implementation(bool bAccepted, const FString& Reason)
{
    ++Answers;
    Accepted += bAccepted;
    LastAnswer = Reason;
    UE_LOG(LogTemp, Display, TEXT("AlpinePass spell %s: %s"), bAccepted ? TEXT("accepted") : TEXT("refused"), *Reason);
}

// ---------------------------------------------------------------------------------------------

void UAlpinePassFeature::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    // Every peer registers before Succession's first plan, so their registry digests agree.
    AlpinePassArt::RegisterWithSuccession();
}

void UAlpinePassFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_Client)
        return;
    if (AAlpinePass* Pass = World.SpawnActorDeferred<AAlpinePass>(AAlpinePass::StaticClass(), FTransform::Identity))
    {
        Pass->Configure(AlpinePassArt::FromCommandLine(FCommandLine::Get()));
        Pass->FinishSpawning(FTransform::Identity);
    }
}

void UAlpinePassFeature::HorseReady(AHorseRunner& Horse) { AddReplicatedComponent<UAlpinePassRider>(Horse); }

namespace
{
FAutoConsoleCommandWithWorldAndArgs GAlpineSpell(
    TEXT("Alpine.Spell"), TEXT("Ask the server for a spell on the pass: Alpine.Spell thaw|advance [steps=40] [delta=5]."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
        const uint8 Kind = Args.Num() > 0 && Args[0].Equals(TEXT("advance"), ESearchCase::IgnoreCase) ? uint8(alpine::Spell::Advance) : uint8(alpine::Spell::Thaw);
        const int32 Steps = Args.Num() > 1 ? FCString::Atoi(*Args[1]) : 40;
        const double Delta = Args.Num() > 2 ? FCString::Atod(*Args[2]) : 5;
        APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
        if (UAlpinePassRider* Rider = PC && PC->GetPawn() ? PC->GetPawn()->FindComponentByClass<UAlpinePassRider>() : nullptr)
            Rider->RequestSpell(Kind, Steps, Delta);
        else if (AAlpinePass* Pass = AAlpinePass::Find(World); Pass && Pass->HasAuthority())
        {
            FString Why;
            if (!Pass->AddSpell({alpine::Spell(Kind), Steps, Delta}, Why))
                UE_LOG(LogTemp, Warning, TEXT("AlpinePass spell refused: %s"), *Why);
        }
    }));

FAutoConsoleCommandWithWorldAndArgs GAlpineReadout(TEXT("Alpine.Readout"), TEXT("Logs the pass's ice, water and the ground under your horse."),
                                                   FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World) {
                                                       const AAlpinePass* Pass = AAlpinePass::Find(World);
                                                       APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
                                                       const FVector At = PC && PC->GetPawn() ? PC->GetPawn()->GetActorLocation() : FVector::ZeroVector;
                                                       UE_LOG(LogTemp, Display, TEXT("%s"),
                                                              Pass ? *Pass->Readout(At) : TEXT("AlpinePass: not enabled"));
                                                   }));
} // namespace
