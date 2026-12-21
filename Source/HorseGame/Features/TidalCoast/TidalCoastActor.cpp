#include "Features/TidalCoast/TidalCoastActor.h"

#include "Components/AudioComponent.h"
#include "Components/BoxComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/PlanetGround/PlanetGroundActor.h"
#include "Features/Weather/Soundscape.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "ProceduralMeshComponent.h"
#include "TimerManager.h"

namespace
{
FColor TidalCoastPaint(uint32 Hex)
{
    const genfield::Rgb C = genfield::detail::paint(double((Hex >> 16) & 255), double((Hex >> 8) & 255), double(Hex & 255));
    return FColor(C.r, C.g, C.b, 0);
}

struct FTidalCoastMesh
{
    TArray<FVector> V, N;
    TArray<int32> T;
    TArray<FColor> C;

    void Tri(const FVector& A, const FVector& B, const FVector& D, const FColor& Colour)
    {
        // Unreal's front face for these sections: (B - D) x (A - D) points out.
        const FVector Normal = FVector::CrossProduct(B - D, A - D).GetSafeNormal();
        const int32 First = V.Num();
        V.Append({A, B, D});
        N.Append({Normal, Normal, Normal});
        C.Append({Colour, Colour, Colour});
        T.Append({First, First + 1, First + 2});
    }
    void Quad(const FVector& A, const FVector& B, const FVector& D, const FVector& E, const FColor& Colour)
    {
        Tri(A, B, D, Colour);
        Tri(A, D, E, Colour);
    }
    // A low box lying along Yaw: Length along, Width across, Height up, its base centred on At.
    void Slab(const FVector& At, float YawDegrees, float Length, float Width, float Height, const FColor& Top, const FColor& Side)
    {
        const FVector X = FRotator(0, YawDegrees, 0).Vector() * (Length / 2), Y = FRotator(0, YawDegrees + 90, 0).Vector() * (Width / 2);
        const FVector Z(0, 0, Height);
        const FVector P[4] = {At - X - Y, At + X - Y, At + X + Y, At - X + Y};
        Quad(P[0] + Z, P[3] + Z, P[2] + Z, P[1] + Z, Top);
        for (int32 K = 0; K < 4; ++K)
            Quad(P[K], P[K] + Z, P[(K + 1) % 4] + Z, P[(K + 1) % 4], Side);
    }
    // A faceted spire: a ring of Sides corners at the base narrowing to a cap.
    void Spire(const FVector& Base, float Radius, float Height, float CapShare, int32 Sides, const FColor& Low, const FColor& High)
    {
        const FVector Top = Base + FVector(0, 0, Height);
        for (int32 K = 0; K < Sides; ++K)
        {
            const float A0 = 2 * UE_PI * K / Sides, A1 = 2 * UE_PI * (K + 1) / Sides;
            const FVector B0 = Base + FVector(FMath::Cos(A0), FMath::Sin(A0), 0) * Radius, B1 = Base + FVector(FMath::Cos(A1), FMath::Sin(A1), 0) * Radius;
            const FVector T0 = Top + FVector(FMath::Cos(A0 + 0.3f), FMath::Sin(A0 + 0.3f), 0) * Radius * CapShare;
            const FVector T1 = Top + FVector(FMath::Cos(A1 + 0.3f), FMath::Sin(A1 + 0.3f), 0) * Radius * CapShare;
            Quad(B0, T0, T1, B1, K % 2 ? Low : High);
            Tri(T0, Top + FVector(0, 0, Radius * CapShare * 0.3f), T1, High);
        }
    }
    // One leaning blade of grass.
    void Blade(const FVector& Base, const FVector& Tip, float Radius, const FColor& Low, const FColor& High)
    {
        FVector P[3];
        for (int32 K = 0; K < 3; ++K)
            P[K] = Base + FVector(FMath::Cos(2 * UE_PI * K / 3), FMath::Sin(2 * UE_PI * K / 3), 0) * Radius;
        for (int32 K = 0; K < 3; ++K)
        {
            const FVector Normal = FVector::CrossProduct(Tip - P[K], P[(K + 1) % 3] - P[K]).GetSafeNormal();
            const int32 First = V.Num();
            V.Append({P[K], Tip, P[(K + 1) % 3]});
            N.Append({Normal, Normal, Normal});
            C.Append({Low, High, Low});
            T.Append({First, First + 1, First + 2});
        }
    }
};

UMaterialInterface* TidalCoastMaterial(const TCHAR* Path)
{
    UMaterialInterface* M = LoadObject<UMaterialInterface>(nullptr, Path);
    return M ? M : LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"));
}
} // namespace

// ---------------------------------------------------------------------------------------------

TidalCoastArt::FRequest TidalCoastArt::FromCommandLine(const TCHAR* CommandLine)
{
    FRequest Out;
    FParse::Value(CommandLine, TEXT("TidalCoastSeed="), Out.Seed);
    FParse::Value(CommandLine, TEXT("TidalCoastStep="), Out.Step);
    FParse::Value(CommandLine, TEXT("TidalCoastRate="), Out.Rate);
    FString At;
    if (FParse::Value(CommandLine, TEXT("TidalCoastAt="), At))
    {
        if (At.Equals(TEXT("High"), ESearchCase::IgnoreCase))
            Out.At = 1;
        else if (At.Equals(TEXT("Low"), ESearchCase::IgnoreCase))
            Out.At = -1;
        else
            UE_LOG(LogTemp, Warning, TEXT("TidalCoast: unknown -TidalCoastAt=%s; use High or Low"), *At);
    }
    Out.Step = FMath::Clamp(Out.Step, 0, 100000000);
    Out.Rate = FMath::Clamp(Out.Rate, 0.f, 60.f);
    return Out;
}

coast::Site TidalCoastArt::SiteFor(const genfield::Field& Field, const UWorld* World)
{
    const UPlanetGroundFeature* Planet = World ? World->GetSubsystem<UPlanetGroundFeature>() : nullptr;
    if (Planet && Planet->IsReady() && Field.ground)
    {
        const auto& Framed = static_cast<const planetground::ArenaGround&>(*Field.ground);
        const double Cx = Field.layout.originX + Field.layout.patchSize * Field.layout.patchesX / 2;
        const double Cy = Field.layout.originY + Field.layout.patchSize * Field.layout.patchesY / 2;
        return coast::fromPlanet(Planet->GetSnapshot(), Planet->GetAnchor().face, Framed.planetX(Cx), Framed.planetY(Cy));
    }
    return coast::authored();
}

FTransform TidalCoastArt::WallTransform(const coast::Wall& Wall, FVector& OutExtent)
{
    OutExtent = FVector(Wall.halfLength, Wall.halfWidth, Wall.halfHeight);
    return FTransform(FRotator(0, Wall.yaw, 0), FVector(Wall.x, Wall.y, Wall.z));
}

void TidalCoastArt::ToSection(const std::vector<stream::WaterVertex>& Sheet, TArray<FVector>& Vertices, TArray<int32>& Triangles,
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
        const genfield::Rgb C = coast::waterColour(W.depth);
        Colours.Add(FColor(C.r, C.g, C.b, uint8(FMath::Clamp(W.foam, 0.0, 1.0) * 255)));
    }
}

// ---------------------------------------------------------------------------------------------

ATidalCoast::ATidalCoast()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickInterval = 0.05f;
    // Static, so the walls under it can be static.
    USceneComponent* Origin = CreateDefaultSubobject<USceneComponent>(TEXT("Origin"));
    Origin->SetMobility(EComponentMobility::Static);
    SetRootComponent(Origin);
}

void ATidalCoast::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(ATidalCoast, Seed, COND_InitialOnly);
    DOREPLIFETIME(ATidalCoast, Rate);
    DOREPLIFETIME(ATidalCoast, ServerGroundDigest);
    DOREPLIFETIME(ATidalCoast, Clock);
}

ATidalCoast* ATidalCoast::Find(const UWorld* World)
{
    if (!World)
        return nullptr;
    TActorIterator<ATidalCoast> It(const_cast<UWorld*>(World));
    return It ? *It : nullptr;
}

void ATidalCoast::Configure(const TidalCoastArt::FRequest& Request)
{
    Seed = Request.Seed;
    Rate = Request.Rate;
    StartStep = Request.Step;
    StartAt = Request.At;
    Clock.Step = Request.Step;
}

TidalCoastArt::FRequest ATidalCoast::GetRequest() const
{
    TidalCoastArt::FRequest R;
    R.Seed = Seed;
    R.Rate = Rate;
    R.Step = HasAuthority() ? StartStep : Clock.Step;
    R.At = HasAuthority() ? StartAt : 0;
    return R;
}

void ATidalCoast::Publish(int32 Step, uint64 Digest)
{
    Clock.Step = Step;
    Clock.TideDigest = Digest;
}

void ATidalCoast::BeginPlay()
{
    Super::BeginPlay();
    SetActorTickEnabled(HasAuthority()); // Only the server moves the tide.
    Hand(); // The server, and a client whose initial properties arrived before BeginPlay.
}

void ATidalCoast::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!HasAuthority() || Rate <= 0)
        return;
    UTidalCoastFeature* Feature = GetWorld()->GetSubsystem<UTidalCoastFeature>();
    if (!Feature || !Feature->IsReady())
        return;
    // The server owns the tide: one step every Rate seconds, at most a few per frame after a hitch.
    Carry += DeltaSeconds;
    for (int32 K = 0; K < 4 && Carry >= Rate; ++K)
    {
        Carry -= Rate;
        Feature->AdvanceTo(Clock.Step + 1);
    }
    Carry = FMath::Min(Carry, Rate);
}

void ATidalCoast::OnRep_Request()
{
    if (HasActorBegunPlay())
        Hand();
}

void ATidalCoast::OnRep_Ground()
{
    if (UTidalCoastFeature* Feature = GetWorld() ? GetWorld()->GetSubsystem<UTidalCoastFeature>() : nullptr)
        Feature->ServerGroundArrived(ServerGroundDigest);
}

void ATidalCoast::OnRep_Clock()
{
    // A clock without a digest was configured but never published: nothing to compare yet.
    if (Clock.TideDigest == 0)
        return;
    if (UTidalCoastFeature* Feature = GetWorld() ? GetWorld()->GetSubsystem<UTidalCoastFeature>() : nullptr)
        Feature->ClockArrived(Clock);
}

void ATidalCoast::Hand()
{
    UTidalCoastFeature* Feature = GetWorld() ? GetWorld()->GetSubsystem<UTidalCoastFeature>() : nullptr;
    if (!Feature)
    {
        UE_LOG(LogTemp, Warning, TEXT("TidalCoast definition arrived, but this peer lacks -PastureFeatures=TidalCoast"));
        return;
    }
    Feature->SetRequest(GetRequest());
    if (ServerGroundDigest != 0)
        Feature->ServerGroundArrived(ServerGroundDigest);
    if (!HasAuthority() && Clock.TideDigest != 0)
        Feature->ClockArrived(Clock);
}

UBoxComponent* ATidalCoast::AddWall(const coast::Wall& Wall, const TCHAR* Prefix)
{
    FVector Extent;
    const FTransform At = TidalCoastArt::WallTransform(Wall, Extent);
    const FName Name(*FString::Printf(TEXT("%s_%016llx"), Prefix, static_cast<unsigned long long>(Wall.id)));
    auto* Box = NewObject<UBoxComponent>(this, Name);
    Box->SetBoxExtent(Extent, false);
    Box->SetMobility(EComponentMobility::Static);
    Box->SetCollisionProfileName(TEXT("BlockAll"));
    Box->SetGenerateOverlapEvents(false);
    Box->CanCharacterStepUpOn = ECB_No;
    Box->SetHiddenInGame(true);
    Box->SetWorldTransform(At);
    Box->SetupAttachment(GetRootComponent());
    Box->SetNetAddressable();
    Box->RegisterComponent();
    return Box;
}

void ATidalCoast::BuildWalls(const coast::Ground& Ground)
{
    ClearWalls();
    for (const coast::Wall& Wall : Ground.rimWalls())
        RimWalls.Add(AddWall(Wall, TEXT("CoastRim")));
    for (const coast::Wall& Wall : Ground.closureWalls())
    {
        UBoxComponent* Box = AddWall(Wall, TEXT("CoastClosure"));
        Box->SetCollisionEnabled(bClosedHere ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
        ClosureWalls.Add(Box);
    }
}

void ATidalCoast::ClearWalls()
{
    for (TArray<TObjectPtr<UBoxComponent>>* List : {&RimWalls, &ClosureWalls})
    {
        for (UBoxComponent* Old : *List)
            if (Old)
            {
                // Free the deterministic name first: a rebuild reuses it before garbage collection runs.
                Old->Rename(nullptr, nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
                Old->DestroyComponent();
            }
        List->Reset();
    }
}

void ATidalCoast::SetClosed(bool bInClosed)
{
    if (bInClosed == bClosedHere && ClosureWallsBlocking() == (bInClosed ? ClosureWalls.Num() : 0))
        return;
    bClosedHere = bInClosed;
    for (UBoxComponent* Box : ClosureWalls)
        if (Box)
            Box->SetCollisionEnabled(bInClosed ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
}

int32 ATidalCoast::ClosureWallsBlocking() const
{
    int32 N = 0;
    for (const UBoxComponent* Box : ClosureWalls)
        N += Box && Box->GetCollisionEnabled() != ECollisionEnabled::NoCollision;
    return N;
}

bool ATidalCoast::IsClosureWall(const UPrimitiveComponent* Component) const
{
    for (const UBoxComponent* Wall : ClosureWalls)
        if (Wall == Component)
            return true;
    return false;
}

bool ATidalCoast::IsRimWall(const UPrimitiveComponent* Component) const
{
    for (const UBoxComponent* Wall : RimWalls)
        if (Wall == Component)
            return true;
    return false;
}

// ---------------------------------------------------------------------------------------------

ATidalCoastWater::ATidalCoastWater()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickInterval = 1.f / 30;
    Water = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Water"));
    Water->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Water->SetCastShadow(false);
    RootComponent = Water;
    Dressing = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Dressing"));
    Dressing->SetupAttachment(Water);
    Dressing->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Breakers = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Breakers"));
    Breakers->SetupAttachment(Water);
    Breakers->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Breakers->SetCastShadow(false);
}

void ATidalCoastWater::Build(const coast::Ground& Ground)
{
    LastStep = -1;
    LastLevel = -1e9;
    LastHigh = -1e9, LastLow = 1e9;
    if (!FApp::CanEverRender())
        return;
    if (UStaticMesh* Puff = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Features/PineValley/Puff.Puff")))
        Breakers->SetStaticMesh(Puff);
    // The ground's cut edge on the field's rims, so the diorama reads as a solid block, and the
    // distant stacks out to sea. Both never change.
    FTidalCoastMesh M;
    const genfield::Layout& L = Ground.layout();
    const double B = Ground.baseZ() - 2;
    const FColor Earth = TidalCoastPaint(0x6E5A44), Stratum = TidalCoastPaint(0x8A7052), Rock = TidalCoastPaint(0x77736A),
                 RockTop = TidalCoastPaint(0x9C978A);
    const int64 Nx = L.patchesX * genfield::cellsPerPatch(L), Ny = L.patchesY * genfield::cellsPerPatch(L);
    auto Edge = [&](int64 I0, int64 J0, int64 I1, int64 J1, bool bOutwardLeft) {
        const double X0 = genfield::latticeX(L, I0), Y0 = genfield::latticeY(L, J0), X1 = genfield::latticeX(L, I1), Y1 = genfield::latticeY(L, J1);
        const double H0 = Ground.builtHeight(X0, Y0), H1 = Ground.builtHeight(X1, Y1);
        if (H0 < B + 7 && H1 < B + 7)
            return;
        const FVector A(X0, Y0, B), D(X1, Y1, B), A1(X0, Y0, H0), D1(X1, Y1, H1);
        const FColor Band = ((I0 + J0) / 6) % 2 ? Earth : Stratum;
        if (bOutwardLeft)
            M.Quad(A, A1, D1, D, Band);
        else
            M.Quad(D, D1, A1, A, Band);
    };
    for (int64 I = 0; I < Nx; ++I)
    {
        Edge(I, 0, I + 1, 0, true);
        Edge(I, Ny, I + 1, Ny, false);
    }
    for (int64 J = 0; J < Ny; ++J)
    {
        Edge(0, J, 0, J + 1, false);
        Edge(Nx, J, Nx, J + 1, true);
    }
    for (const auto& S : Ground.distantStacks())
    {
        M.Spire(FVector(S.x, S.y, S.base), float(S.radius), float((S.top - S.base) * 0.62), 0.62f, 7, Rock, RockTop);
        M.Spire(FVector(S.x + S.radius * 0.15, S.y, S.base + (S.top - S.base) * 0.6), float(S.radius * 0.55), float((S.top - S.base) * 0.4), 0.35f, 6,
                Rock, RockTop);
    }
    Dressing->CreateMeshSection(0, M.V, M.T, M.N, TArray<FVector2D>(), M.C, TArray<FProcMeshTangent>(), false);
    Dressing->SetMaterial(0, TidalCoastMaterial(TEXT("/Game/Features/PineValley/Paint.Paint")));
    // The surf's voice, where Weather's soundscape renders audio.
    if (!Voice)
        if (UWorld* World = GetWorld())
        {
            const coast::P2 Shore = Ground.worldOf(300, 300);
            Voice = USoundscape::AddWater(World, FVector(Shore.x, Shore.y, Ground.tide().msl()), 2600.f, 0.3f + 0.5f * float(Ground.site().wave), 0.55f);
        }
}

void ATidalCoastWater::Show(const coast::Ground& Ground, int32 Step)
{
    const double Level = Ground.tide().level(Step);
    const bool bMoved = FMath::Abs(Level - LastLevel) >= 0.5;
    LastStep = Step;
    // Surf and kit are counted on every peer that has this actor, so the probe can compare them.
    const std::vector<coast::Surf> Marks = Ground.surf(Level);
    SurfTotal = int32(Marks.size());
    Kit(Ground, Step);
    if (!FApp::CanEverRender())
    {
        LastLevel = Level;
        return;
    }
    Surf.Reset();
    for (const coast::Surf& S : Marks)
    {
        FSurfMark Mark;
        Mark.At = FVector(S.x, S.y, S.z + 1.5);
        Mark.Dir = FVector(S.dirX, S.dirY, 0);
        Mark.Size = float(S.size * (0.6 + 0.6 * S.energy));
        Mark.Kind = uint8(S.kind);
        Mark.Phase = float(genfield::unit(genfield::mix(uint64(int64(S.x)) * 73856093ull ^ uint64(int64(S.y)) * 19349663ull)));
        Surf.Add(Mark);
    }
    if (Breakers->GetStaticMesh() && Breakers->GetInstanceCount() != Surf.Num())
    {
        Breakers->ClearInstances();
        TArray<FTransform> Ts;
        Ts.Init(FTransform(FQuat::Identity, FVector(0, 0, -10000), FVector::ZeroVector), Surf.Num());
        Breakers->AddInstances(Ts, false);
    }
    if (!bMoved)
        return;
    LastLevel = Level;
    // The sea sheet, then the water's cut edge where the sea meets the field's rim.
    const genfield::Layout& L = Ground.layout();
    const genfield::Region All{0, 0, L.patchesX * genfield::cellsPerPatch(L), L.patchesY * genfield::cellsPerPatch(L)};
    TArray<FVector> Vertices, Normals;
    TArray<int32> Indices;
    TArray<FColor> Colours;
    TidalCoastArt::ToSection(Ground.sheetAt(Level, All), Vertices, Indices, Normals, Colours);
    UMaterialInterface* Surface = TidalCoastMaterial(TEXT("/Game/Features/PineValley/Stream.Stream"));
    Water->CreateMeshSection(0, Vertices, Indices, Normals, TArray<FVector2D>(), Colours, TArray<FProcMeshTangent>(), false);
    Water->SetMaterial(0, Surface);
    FTidalCoastMesh Skirt;
    const genfield::Rgb DeepRgb = coast::waterColour(400);
    const FColor Deep(DeepRgb.r, DeepRgb.g, DeepRgb.b, 0);
    const double B = Ground.baseZ() - 2;
    auto Edge = [&](int64 I0, int64 J0, int64 I1, int64 J1, bool bOutwardLeft) {
        const double X0 = genfield::latticeX(L, I0), Y0 = genfield::latticeY(L, J0), X1 = genfield::latticeX(L, I1), Y1 = genfield::latticeY(L, J1);
        const stream::Water W0 = Ground.water(X0, Y0, Level), W1 = Ground.water(X1, Y1, Level);
        if (!(W0.wet && W1.wet))
            return;
        const FVector A(X0, Y0, B), D(X1, Y1, B), A1(X0, Y0, W0.level), D1(X1, Y1, W1.level);
        if (bOutwardLeft)
            Skirt.Quad(A, A1, D1, D, Deep);
        else
            Skirt.Quad(D, D1, A1, A, Deep);
    };
    for (int64 I = 0; I < All.x1; ++I)
    {
        Edge(I, 0, I + 1, 0, true);
        Edge(I, All.y1, I + 1, All.y1, false);
    }
    for (int64 J = 0; J < All.y1; ++J)
    {
        Edge(0, J, 0, J + 1, false);
        Edge(All.x1, J, All.x1, J + 1, true);
    }
    if (Skirt.V.Num())
    {
        Water->CreateMeshSection(1, Skirt.V, Skirt.T, Skirt.N, TArray<FVector2D>(), Skirt.C, TArray<FProcMeshTangent>(), false);
        Water->SetMaterial(1, Surface);
    }
    else
        Water->ClearMeshSection(1);
    if (Voice)
    {
        double Sum = 0;
        int32 N = 0;
        FVector Mean = FVector::ZeroVector;
        for (const FSurfMark& Mark : Surf)
            if (Mark.Kind == coast::Surf::Breaker)
                Mean += Mark.At, Sum += Mark.Size, ++N;
        if (N > 0)
            Voice->SetWorldLocation(Mean / N);
        Voice->SetVolumeMultiplier(N > 0 ? 0.25f + 0.5f * float(Ground.site().wave) : 0.1f);
    }
}

void ATidalCoastWater::Kit(const coast::Ground& Ground, int32 Step)
{
    // The strandline moves only when the last high or low water does.
    const double High = Ground.tide().lastHigh(Step), Low = Ground.tide().lastLow(Step);
    if (FMath::Abs(High - LastHigh) < 2 && FMath::Abs(Low - LastLow) < 2)
        return;
    LastHigh = High, LastLow = Low;
    const std::vector<coast::Item> Items = Ground.items(Step);
    ItemTotal = int32(Items.size());
    if (!FApp::CanEverRender())
        return;
    FTidalCoastMesh M;
    const FColor Wrack = TidalCoastPaint(0x3E3B24), Kelp = TidalCoastPaint(0x4F5C22), Shell = TidalCoastPaint(0xE6DAC4), ShellSide = TidalCoastPaint(0xC9B89A),
                 Wood = TidalCoastPaint(0xA09482), WoodSide = TidalCoastPaint(0x7E7262), Barnacle = TidalCoastPaint(0x8E8C80),
                 GrassLow = TidalCoastPaint(0x7E8E44), GrassHigh = TidalCoastPaint(0xCBBF7A);
    for (const coast::Item& It : Items)
    {
        const FVector At(It.x, It.y, It.z - 1);
        const float Yaw = float(It.yaw), S = float(It.size);
        switch (It.kind)
        {
        case coast::Item::Wrack:
            M.Slab(At, Yaw, 55 * S, 9 * S, 3, Wrack, Wrack);
            M.Slab(At + FRotator(0, Yaw, 0).Vector() * 20, Yaw + 25, 30 * S, 7 * S, 2.5f, Wrack, Kelp);
            break;
        case coast::Item::Kelp:
            M.Slab(At, Yaw, 80 * S, 6 * S, 2.5f, Kelp, Kelp);
            M.Slab(At + FRotator(0, Yaw + 90, 0).Vector() * 10, Yaw + 40, 50 * S, 5 * S, 2, Kelp, Wrack);
            break;
        case coast::Item::Shells:
            for (int32 K = 0; K < 4; ++K)
                M.Spire(At + FRotator(0, Yaw + 90 * K, 0).Vector() * (10 + 6 * K), 3.5f * S, 3 * S, 0.2f, 4, ShellSide, Shell);
            break;
        case coast::Item::Driftwood:
            M.Slab(At, Yaw, 140 * S, 14 * S, 12 * S, Wood, WoodSide);
            M.Slab(At + FRotator(0, Yaw, 0).Vector() * 45 * S, Yaw + 35, 70 * S, 9 * S, 9 * S, Wood, WoodSide);
            break;
        case coast::Item::Barnacles:
            for (int32 K = 0; K < 5; ++K)
                M.Spire(At + FVector(0, 0, 6 * K) + FRotator(0, Yaw + 70 * K, 0).Vector() * 8, 3, 3, 0.4f, 5, Barnacle, Shell);
            break;
        case coast::Item::DuneGrass:
            for (int32 K = 0; K < 5; ++K)
            {
                const FVector Dir = FRotator(0, Yaw + 72 * K, 0).Vector();
                M.Blade(At + Dir * 5, At + Dir * 16 + FVector(0, 0, 34 + 8 * (K % 3)), 2.2f, GrassLow, GrassHigh);
            }
            break;
        }
    }
    Dressing->CreateMeshSection(1, M.V, M.T, M.N, TArray<FVector2D>(), M.C, TArray<FProcMeshTangent>(), false);
    Dressing->SetMaterial(1, TidalCoastMaterial(TEXT("/Game/Features/PineValley/Paint.Paint")));
}

void ATidalCoastWater::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!Breakers->GetStaticMesh() || Breakers->GetInstanceCount() != Surf.Num() || Surf.Num() == 0)
        return;
    Clock += DeltaSeconds;
    // Each breaker rolls a little way up the beach, flattens and starts again; crests drift in more
    // slowly and the foam line breathes at the water's edge.
    TArray<FTransform> Ts;
    Ts.Reserve(Surf.Num());
    for (const FSurfMark& Mark : Surf)
    {
        const float Period = Mark.Kind == coast::Surf::Crest ? 3.2f : Mark.Kind == coast::Surf::Breaker ? 2.2f : 1.6f;
        const float T = FMath::Frac(Clock / Period + Mark.Phase);
        const FRotator Along(0, Mark.Dir.Rotation().Yaw + 90, 0);
        FVector Scale;
        FVector At = Mark.At;
        if (Mark.Kind == coast::Surf::Breaker)
        {
            At += Mark.Dir * (70 * T);
            Scale = FVector(Mark.Size * 2.4f * (1 - 0.3f * T), 0.45f * (1 + T), 0.32f * (1 - T * T));
        }
        else if (Mark.Kind == coast::Surf::Crest)
        {
            At += Mark.Dir * (40 * T);
            Scale = FVector(Mark.Size * 2.8f, 0.22f, 0.12f * FMath::Sin(T * UE_PI));
        }
        else
            Scale = FVector(Mark.Size * (1.1f + 0.3f * FMath::Sin(T * 2 * UE_PI)), 0.5f, 0.06f);
        Ts.Add(FTransform(Along.Quaternion(), At, Scale));
    }
    Breakers->BatchUpdateInstancesTransforms(0, Ts, true, true, true);
}

// ---------------------------------------------------------------------------------------------

void UTidalCoastFeature::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    FString List;
    FParse::Value(FCommandLine::Get(), TEXT("PastureFeatures="), List, false);
    if (IsListed(List, TEXT("Watercourse")) || IsListed(List, TEXT("StreamFord")))
    {
        // All three reshape the whole field; one at a time. Watercourse's river reaches the coast
        // through coast::RiverMouth::fromChannel (see the README).
        bExclusive = false;
        UE_LOG(LogTemp, Error, TEXT("TidalCoast, Watercourse and StreamFord each reshape the whole field; enable one. TidalCoast stays off."));
        return;
    }
    // PlanetGround first, so its source is in place for this one to wrap.
    if (IsListed(List, TEXT("PlanetGround")))
        Collection.InitializeDependency<UPlanetGroundFeature>();
    if (UGenerationFieldFeature* Field = Collection.InitializeDependency<UGenerationFieldFeature>())
    {
        Previous = Field->GetSource();
        Field->SetSource([this](genfield::Field& Next) { return Fill(Next); });
    }
    else
        UE_LOG(LogTemp, Warning, TEXT("TidalCoast needs -PastureFeatures=GenerationField as well"));
}

void UTidalCoastFeature::Deinitialize()
{
    if (bExclusive)
        if (UGenerationFieldFeature* Field = GetWorld() ? GetWorld()->GetSubsystem<UGenerationFieldFeature>() : nullptr)
            Field->SetSource(Previous);
    Previous = {};
    Super::Deinitialize();
}

void UTidalCoastFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    bServer = World.GetNetMode() != NM_Client;
    if (!bServer || !bExclusive)
        return;
    FActorSpawnParameters Params;
    Params.bDeferConstruction = true;
    auto* Spawned = World.SpawnActor<ATidalCoast>(ATidalCoast::StaticClass(), FTransform::Identity, Params);
    if (!Spawned)
        return;
    Spawned->Configure(TidalCoastArt::FromCommandLine(FCommandLine::Get()));
    Definition = Spawned;
    Spawned->FinishSpawning(FTransform::Identity);
}

void UTidalCoastFeature::SetRequest(const TidalCoastArt::FRequest& InRequest)
{
    if (!bExclusive)
        return;
    const bool bSame = bHasRequest && Request.Seed == InRequest.Seed;
    Request = InRequest;
    bHasRequest = true;
    if (bSame)
        return;
    Built.reset();
    BuiltOn = nullptr;
    bApplied = false;
    if (AGenerationField* Field = AGenerationField::Find(GetWorld()))
        Field->Refresh();
}

bool UTidalCoastFeature::Fill(genfield::Field& Next)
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
    const coast::Site Site = TidalCoastArt::SiteFor(Next, GetWorld());
    coast::Design Design;
    Design.seed = Request.Seed ? uint64(Request.Seed) : Next.seed;
    const coast::Built Carved = coast::build(Next, Site, Design);
    BuiltOn = Next.ground.get();
    BuiltLayout = Layout;
    BuiltSeed = Next.seed;
    BuiltPatches = Patches;
    if (!Carved.ok())
    {
        if (!bRefusedLogged)
            UE_LOG(LogTemp, Error, TEXT("TidalCoast refused: %s. The field keeps its ground without the coast."), UTF8_TO_TCHAR(Carved.error.c_str()));
        bRefusedLogged = true;
        Built.reset();
        bApplied = false;
        // A refusal after an earlier coast: take its walls and water away with it.
        if (Definition)
            Definition->ClearWalls();
        if (WaterActor)
            WaterActor->Destroy();
        WaterActor = nullptr;
        return true;
    }
    UE_LOG(LogTemp, Display, TEXT("TidalCoast site (%s, sky %s): seaward (%.0f, %.0f), tide range %.0f cm (site factor %.2f), river fill %.2f (%s), waves %.2f"),
           UTF8_TO_TCHAR(Site.source.c_str()), UTF8_TO_TCHAR(Site.sky.source.c_str()), Site.dirX, Site.dirY,
           Carved.ground->tide().highest() - Carved.ground->tide().lowest(), Carved.ground->tide().siteFactor(), Site.river.fill,
           UTF8_TO_TCHAR(Site.river.source.c_str()), Site.wave);
    Built = Carved.ground;
    Next.ground = Built;
    bApplied = false;
    if (AGenerationField* Field = AGenerationField::Find(GetWorld()); Field && !bApplyQueued)
    {
        bApplyQueued = true;
        if (Field->IsBuilt())
        {
            // Fill runs inside the field's rebuild, before it drops the old build: ask on the next tick.
            TWeakObjectPtr<UTidalCoastFeature> WeakThis(this);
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

void UTidalCoastFeature::Applied(AGenerationField& Field)
{
    bApplyQueued = false;
    if (!Built || Field.Definition().ground != Built)
        return; // Built without the coast (refused), or replaced since.
    bApplied = true;
    LocalGroundDigest = coast::groundDigest(*Built);
    if (!Definition)
        Definition = ATidalCoast::Find(GetWorld());
    if (Definition)
        Definition->BuildWalls(*Built);
    UE_LOG(LogTemp, Display, TEXT("TidalCoast built on %s: %d rim walls, %d closure walls, crest %.1f, spring high %.1f, low %.1f, ground %016llx"),
           bServer ? TEXT("server") : TEXT("client"), Definition ? Definition->RimWallCount() : 0, Definition ? Definition->ClosureWallCount() : 0,
           Built->crestHeight(), Built->tide().highest(), Built->tide().lowest(), LocalGroundDigest);
    if (bServer && Definition)
        Definition->SetServerGroundDigest(LocalGroundDigest);
    if (GetWorld()->GetNetMode() != NM_DedicatedServer)
    {
        if (!WaterActor)
            WaterActor = GetWorld()->SpawnActor<ATidalCoastWater>(ATidalCoastWater::StaticClass(), FTransform::Identity);
        if (WaterActor)
            WaterActor->Build(*Built);
    }
    int32 Start = bServer ? (Definition ? Definition->GetClock().Step : Request.Step) : (bHasClock ? ServerClock.Step : Request.Step);
    // -TidalCoastAt picks the start once; a later rebuild keeps the running clock. While the clock has
    // not moved yet (a held tide, or the planet arriving), it follows the new coast's spring.
    if (bServer && Request.At != 0 && (ResolvedAt < 0 || Start == ResolvedAt))
        ResolvedAt = Start = Request.At > 0 ? Built->tide().springHigh() : Built->tide().springLow();
    ShowStep(Start);
}

void UTidalCoastFeature::ShowStep(int32 InStep)
{
    if (!IsReady())
        return;
    Step = FMath::Max(0, InStep);
    LocalTideDigest = coast::tideDigest(*Built, Step);
    const bool bClosed = Built->closedAt(Step);
    if (Definition)
        Definition->SetClosed(bClosed);
    if (bServer && Definition)
        Definition->Publish(Step, LocalTideDigest);
    if (WaterActor)
        WaterActor->Show(*Built, Step);
    // Every 20 steps and whenever the shortcut opens or closes; clients log the first step they show.
    const bool bLogNow = bServer ? Step % 20 == 0 || int32(bClosed) != LastLoggedClosed : LastLoggedClosed < 0;
    if (bLogNow)
        UE_LOG(LogTemp, Display, TEXT("TidalCoast step %d: level %.1f, shortcut %s, tide %016llx"), Step, Built->tide().level(Step),
               bClosed ? TEXT("closed") : TEXT("open"), LocalTideDigest);
    LastLoggedClosed = int32(bClosed);
    if (!bServer && bHasClock && Step == ServerClock.Step && LocalTideDigest != ServerClock.TideDigest)
        UE_LOG(LogTemp, Error, TEXT("TidalCoast desync at step %d: this client %016llx, the server %016llx"), Step, LocalTideDigest, ServerClock.TideDigest);
}

void UTidalCoastFeature::AdvanceTo(int32 InStep)
{
    if (bServer)
        ShowStep(InStep);
}

void UTidalCoastFeature::ServerGroundArrived(uint64 Digest)
{
    ServerGroundDigest = Digest;
    if (!bServer && bApplied && LocalGroundDigest != Digest)
        UE_LOG(LogTemp, Error, TEXT("TidalCoast ground desync: this client %016llx, the server %016llx"), LocalGroundDigest, Digest);
}

void UTidalCoastFeature::ClockArrived(const FTidalCoastClock& InClock)
{
    ServerClock = InClock;
    bHasClock = true;
    if (!bServer)
        ShowStep(InClock.Step);
}

bool UTidalCoastFeature::DigestsMatch() const
{
    if (bServer)
        return IsReady();
    return IsReady() && ServerGroundDigest != 0 && LocalGroundDigest == ServerGroundDigest && bHasClock && Step == ServerClock.Step &&
           LocalTideDigest == ServerClock.TideDigest;
}

stream::Water UTidalCoastFeature::WaterAt(const FVector& World) const
{
    if (!IsReady())
        return {};
    return Built->water(World.X, World.Y, Built->tide().level(Step));
}
