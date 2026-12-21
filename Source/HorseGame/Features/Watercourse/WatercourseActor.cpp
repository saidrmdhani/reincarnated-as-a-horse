#include "Features/Watercourse/WatercourseActor.h"

#include "Components/AudioComponent.h"
#include "Components/BoxComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/PlanetGround/PlanetGroundActor.h"
#include "Features/StreamFord/StreamFordActor.h"
#include "Features/Weather/Soundscape.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "ProceduralMeshComponent.h"
#include "TimerManager.h"

namespace
{
const FTransform WatercourseHidden(FQuat::Identity, FVector(0, 0, -10000), FVector::ZeroVector);

// A stable 0–1 phase per effect, so the animation does not jump when the list is rebuilt.
float WatercoursePhase(const course::Effect& E)
{
    const uint64 H = genfield::mix(uint64(int64(E.x)) * 73856093ull ^ uint64(int64(E.y)) * 19349663ull ^ uint64(E.kind));
    return float(genfield::unit(H));
}

FColor WatercoursePaint(uint32 Hex)
{
    const genfield::Rgb C = genfield::detail::paint(double((Hex >> 16) & 255), double((Hex >> 8) & 255), double(Hex & 255));
    return FColor(C.r, C.g, C.b, 0);
}

// One thin leaning blade: a three-sided spike from a triangle at the ground to a tip.
void WatercourseBlade(TArray<FVector>& V, TArray<int32>& T, TArray<FVector>& N, TArray<FColor>& C, const FVector& Base, const FVector& Tip,
                      float Radius, const FColor& Low, const FColor& High)
{
    FVector Corners[3];
    for (int32 K = 0; K < 3; ++K)
    {
        const float A = 2 * UE_PI * K / 3;
        Corners[K] = Base + FVector(FMath::Cos(A), FMath::Sin(A), 0) * Radius;
    }
    for (int32 K = 0; K < 3; ++K)
    {
        const FVector& P0 = Corners[K];
        const FVector& P1 = Corners[(K + 1) % 3];
        const FVector Normal = FVector::CrossProduct(Tip - P0, P1 - P0).GetSafeNormal();
        const int32 First = V.Num();
        V.Append({P0, Tip, P1});
        N.Append({Normal, Normal, Normal});
        C.Append({Low, High, Low});
        T.Append({First, First + 1, First + 2});
    }
}
} // namespace

// ---------------------------------------------------------------------------------------------

bool WatercourseArt::ParseSeason(const FString& Name, course::Season& Out)
{
    if (Name.Equals(TEXT("Wet"), ESearchCase::IgnoreCase))
        return Out = course::Season::Wet, true;
    if (Name.Equals(TEXT("Dry"), ESearchCase::IgnoreCase))
        return Out = course::Season::Dry, true;
    if (Name.Equals(TEXT("Cycle"), ESearchCase::IgnoreCase))
        return Out = course::Season::Cycle, true;
    if (Name.Equals(TEXT("DryThenWet"), ESearchCase::IgnoreCase))
        return Out = course::Season::DryThenWet, true;
    return false;
}

WatercourseArt::FRequest WatercourseArt::FromCommandLine(const TCHAR* CommandLine)
{
    FRequest Out;
    FParse::Value(CommandLine, TEXT("WatercourseSeed="), Out.Seed);
    FString Season;
    if (FParse::Value(CommandLine, TEXT("WatercourseSeason="), Season) && !ParseSeason(Season, Out.Season))
        UE_LOG(LogTemp, Warning, TEXT("Watercourse: unknown season %s; use Wet, Dry, Cycle or DryThenWet"), *Season);
    FParse::Value(CommandLine, TEXT("WatercourseStep="), Out.Step);
    FParse::Value(CommandLine, TEXT("WatercourseRate="), Out.Rate);
    Out.bClosed = FParse::Param(CommandLine, TEXT("WatercourseClosed"));
    Out.Step = FMath::Clamp(Out.Step, 0, 1000000);
    Out.Rate = FMath::Clamp(Out.Rate, 0.f, 60.f);
    return Out;
}

course::Hydrology WatercourseArt::HydrologyFor(const genfield::Field& Field, const FRequest& Request, const UWorld* World)
{
    const UPlanetGroundFeature* Planet = World ? World->GetSubsystem<UPlanetGroundFeature>() : nullptr;
    if (Planet && Planet->IsReady() && Field.ground)
    {
        const auto& Framed = static_cast<const planetground::ArenaGround&>(*Field.ground);
        const double Cx = Field.layout.originX + Field.layout.patchSize * Field.layout.patchesX / 2;
        const double Cy = Field.layout.originY + Field.layout.patchSize * Field.layout.patchesY / 2;
        if (Request.bClosed)
            UE_LOG(LogTemp, Warning, TEXT("Watercourse: -WatercourseClosed applies to the test field; planet ground uses the simulator's outlet"));
        return course::fromPlanet(Planet->GetSnapshot(), Planet->GetAnchor().face, Framed.planetX(Cx), Framed.planetY(Cy));
    }
    return course::authored(!Request.bClosed);
}

FTransform WatercourseArt::WallTransform(const course::Blocker& Wall, FVector& OutExtent)
{
    OutExtent = FVector(Wall.halfLength, Wall.halfWidth, Wall.halfHeight);
    return FTransform(FRotator(0, Wall.yaw, 0), FVector(Wall.x, Wall.y, Wall.z));
}

// ---------------------------------------------------------------------------------------------

AWatercourse::AWatercourse()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickInterval = 0.1f;
    // Static, so the bog walls under it can be static.
    USceneComponent* Origin = CreateDefaultSubobject<USceneComponent>(TEXT("Origin"));
    Origin->SetMobility(EComponentMobility::Static);
    SetRootComponent(Origin);
}

void AWatercourse::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(AWatercourse, Seed, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AWatercourse, Season, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AWatercourse, bClosed, COND_InitialOnly);
    DOREPLIFETIME(AWatercourse, Rate);
    DOREPLIFETIME(AWatercourse, ServerGroundDigest);
    DOREPLIFETIME(AWatercourse, Clock);
}

AWatercourse* AWatercourse::Find(const UWorld* World)
{
    if (!World)
        return nullptr;
    TActorIterator<AWatercourse> It(const_cast<UWorld*>(World));
    return It ? *It : nullptr;
}

void AWatercourse::Configure(const WatercourseArt::FRequest& Request)
{
    Seed = Request.Seed;
    Season = uint8(Request.Season);
    bClosed = Request.bClosed;
    Rate = Request.Rate;
    StartStep = Request.Step;
    Clock.Step = Request.Step;
}

WatercourseArt::FRequest AWatercourse::GetRequest() const
{
    WatercourseArt::FRequest R;
    R.Seed = Seed;
    R.Season = course::Season(FMath::Min<uint8>(Season, uint8(course::Season::DryThenWet)));
    R.bClosed = bClosed;
    R.Rate = Rate;
    R.Step = HasAuthority() ? StartStep : Clock.Step;
    return R;
}

void AWatercourse::Publish(int32 Step, uint64 Digest)
{
    Clock.Step = Step;
    Clock.StateDigest = Digest;
}

void AWatercourse::BeginPlay()
{
    Super::BeginPlay();
    Hand(); // The server, and a client whose initial properties arrived before BeginPlay.
}

void AWatercourse::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!HasAuthority() || Rate <= 0)
        return;
    UWatercourseFeature* Feature = GetWorld()->GetSubsystem<UWatercourseFeature>();
    if (!Feature || !Feature->IsReady())
        return;
    // The server owns the seasons: one step every Rate seconds, at most a few per frame after a hitch.
    Carry += DeltaSeconds;
    for (int32 K = 0; K < 4 && Carry >= Rate; ++K)
    {
        Carry -= Rate;
        Feature->AdvanceTo(Clock.Step + 1);
    }
    Carry = FMath::Min(Carry, Rate);
}

void AWatercourse::OnRep_Request()
{
    if (HasActorBegunPlay())
        Hand();
}

void AWatercourse::OnRep_Ground()
{
    if (UWatercourseFeature* Feature = GetWorld() ? GetWorld()->GetSubsystem<UWatercourseFeature>() : nullptr)
        Feature->ServerGroundArrived(ServerGroundDigest);
}

void AWatercourse::OnRep_Clock()
{
    if (UWatercourseFeature* Feature = GetWorld() ? GetWorld()->GetSubsystem<UWatercourseFeature>() : nullptr)
        Feature->ClockArrived(Clock);
}

void AWatercourse::Hand()
{
    UWatercourseFeature* Feature = GetWorld() ? GetWorld()->GetSubsystem<UWatercourseFeature>() : nullptr;
    if (!Feature)
    {
        UE_LOG(LogTemp, Warning, TEXT("Watercourse definition arrived, but this peer lacks -PastureFeatures=Watercourse"));
        return;
    }
    Feature->SetRequest(GetRequest());
    if (ServerGroundDigest != 0)
        Feature->ServerGroundArrived(ServerGroundDigest);
    if (!HasAuthority() && Clock.StateDigest != 0)
        Feature->ClockArrived(Clock);
}

void AWatercourse::BuildWalls(const course::Ground& Ground)
{
    for (UBoxComponent* Old : Walls)
        if (Old)
        {
            // Free the deterministic name first: a rebuild reuses it before garbage collection runs.
            Old->Rename(nullptr, nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
            Old->DestroyComponent();
        }
    Walls.Reset();
    for (const course::Blocker& Wall : Ground.blockers())
    {
        FVector Extent;
        const FTransform At = WatercourseArt::WallTransform(Wall, Extent);
        const FName Name(*FString::Printf(TEXT("Bog_%016llx"), static_cast<unsigned long long>(Wall.id)));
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
        Walls.Add(Box);
    }
}

bool AWatercourse::IsWall(const UPrimitiveComponent* Component) const
{
    for (const UBoxComponent* Wall : Walls)
        if (Wall == Component)
            return true;
    return false;
}

// ---------------------------------------------------------------------------------------------

AWatercourseWater::AWatercourseWater()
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
    auto Batch = [this](const TCHAR* Name) {
        auto* B = CreateDefaultSubobject<UInstancedStaticMeshComponent>(Name);
        B->SetupAttachment(Water);
        B->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        B->SetCastShadow(false);
        return B;
    };
    Foam = Batch(TEXT("Foam"));
    Rings = Batch(TEXT("Rings"));
    Drops = Batch(TEXT("Drops"));
}

void AWatercourseWater::Build(const course::Ground& Ground, const genfield::Field& Field)
{
    Shown = &Ground;
    FieldShown = &Field;
    SheetKey = 0;
    if (!FApp::CanEverRender())
        return;
    if (UStaticMesh* Puff = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Features/PineValley/Puff.Puff")))
        Foam->SetStaticMesh(Puff);
    if (UStaticMesh* Ring = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Features/PineValley/Ring.Ring")))
        Rings->SetStaticMesh(Ring);
    if (UStaticMesh* Droplet = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Features/PineValley/Droplet.Droplet")))
        Drops->SetStaticMesh(Droplet);
    // Reeds along the soft edge, on the reed island and round the seep; roots out of the cutbanks.
    TArray<FVector> V, N;
    TArray<int32> T;
    TArray<FColor> C;
    genfield::Random R{genfield::mix(Field.seed ^ genfield::layerId("watercourse.reeds"))};
    const FColor ReedLow = WatercoursePaint(0x5C6B2E), ReedHigh = WatercoursePaint(0xB7A45A), Root = WatercoursePaint(0x4A3423);
    auto Reed = [&](double X, double Y, double Height) {
        const double Z = genfield::surfaceHeight(Field, X, Y) - 4;
        const int32 Blades = 2 + int32(R.uniform() * 3);
        for (int32 K = 0; K < Blades; ++K)
        {
            const double A = 2 * UE_PI * R.uniform(), Lean = 8 + 14 * R.uniform();
            const FVector Base(X + 4 * FMath::Cos(A), Y + 4 * FMath::Sin(A), Z);
            const FVector Tip = Base + FVector(Lean * FMath::Cos(A), Lean * FMath::Sin(A), Height * (0.7 + 0.3 * R.uniform()));
            WatercourseBlade(V, T, N, C, Base, Tip, 2.2f, ReedLow, ReedHigh);
        }
    };
    const course::Wetland& Marsh = Ground.wetland();
    if (Marsh.pool >= 0)
    {
        const course::Pool& M = Ground.pools()[size_t(Marsh.pool)];
        // A reed band just inside the walls marks where firm ground ends.
        for (int32 K = 0; K < 900; ++K)
        {
            const double X = M.spine.minX - Marsh.soft + (M.spine.maxX - M.spine.minX + 2 * Marsh.soft) * R.uniform();
            const double Y = M.spine.minY - Marsh.soft + (M.spine.maxY - M.spine.minY + 2 * Marsh.soft) * R.uniform();
            const double D = course::detail::nearest(M.spine, X, Y).distance;
            if (D < Ground.wallRadius() - 15 && D > Ground.wallRadius() - 70)
                Reed(X, Y, 80 + 50 * R.uniform());
        }
        for (int32 K = 0; K < 30; ++K)
        {
            const double A = 2 * UE_PI * R.uniform(), Rad = M.islandRadius * FMath::Sqrt(R.uniform()) * 0.85;
            Reed(M.islandX + Rad * FMath::Cos(A), M.islandY + Rad * FMath::Sin(A), 90 + 50 * R.uniform());
        }
    }
    const course::P2 Seep = Ground.seep();
    for (int32 K = 0; K < 14; ++K)
    {
        const double A = 2 * UE_PI * R.uniform(), Rad = 160 * FMath::Sqrt(R.uniform());
        Reed(Seep.x + Rad * FMath::Cos(A), Seep.y + Rad * FMath::Sin(A), 50 + 30 * R.uniform());
    }
    for (const course::Reach& Reach : Ground.reaches())
        if (!Reach.outside.empty())
            for (size_t K = 2; K + 2 < Reach.line.p.size(); K += 2)
            {
                if (FMath::Abs(Reach.outside[K]) < 0.7)
                    continue;
                const course::P2 A = Reach.line.p[K], B = Reach.line.p[K + 1];
                const FVector2D Along = FVector2D(B.x - A.x, B.y - A.y).GetSafeNormal();
                const FVector2D Out = FVector2D(-Along.Y, Along.X) * float(Reach.outside[K]);
                // Roots spill down the cutbank's face, from its lip towards the water.
                const double Lip = Reach.halfWidth[K] + 22;
                for (int32 J = 0; J < 2; ++J)
                {
                    const FVector2D At = FVector2D(A.x, A.y) + Out * Lip + Along * (R.uniform() * 30 - 15);
                    const double Top = genfield::surfaceHeight(Field, At.X, At.Y);
                    const FVector Base(At.X, At.Y, Top - 4);
                    const FVector Tip = Base + FVector(-Out.X * 26, -Out.Y * 26, -24 - 14 * R.uniform());
                    WatercourseBlade(V, T, N, C, Base, Tip, 2.5f, Root, Root);
                }
            }
    Dressing->ClearAllMeshSections();
    if (!V.IsEmpty())
    {
        Dressing->CreateMeshSection(0, V, T, N, TArray<FVector2D>(), C, TArray<FProcMeshTangent>(), false);
        if (UMaterialInterface* Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Features/PineValley/Paint.Paint")))
            Dressing->SetMaterial(0, Paint);
    }
    UE_LOG(LogTemp, Display, TEXT("Watercourse dressing: %d triangles of reeds and roots"), T.Num() / 3);
}

void AWatercourseWater::Show(const course::Ground& Ground, const course::Flow& Flow)
{
    Effects = Ground.effects(Flow);
    if (!FApp::CanEverRender())
    {
        Voices(Ground, Flow);
        return;
    }
    Sheets(Ground, Flow);
    Voices(Ground, Flow);
    // Instance slots: a puff per foam strand and six per mist, a ring per ripple and two per eddy,
    // ten droplets per splash fan, and sixteen spare rings for wakes.
    int32 Puffs = 0, RingCount = 16, DropCount = 0;
    for (const course::Effect& E : Effects)
        switch (E.kind)
        {
        case course::Effect::FoamStrand: Puffs += 1; break;
        case course::Effect::Mist: Puffs += 6; break;
        case course::Effect::Ripple: RingCount += 1; break;
        case course::Effect::Eddy: RingCount += 2; break;
        case course::Effect::SplashFan: DropCount += 10; break;
        }
    auto Size = [](UInstancedStaticMeshComponent* B, int32 Count) {
        if (!B->GetStaticMesh())
            return;
        if (B->GetInstanceCount() == Count)
            return;
        B->ClearInstances();
        TArray<FTransform> Hidden;
        Hidden.Init(WatercourseHidden, Count);
        B->AddInstances(Hidden, false);
    };
    Size(Foam, Puffs);
    Size(Rings, RingCount);
    Size(Drops, DropCount);
}

void AWatercourseWater::Sheets(const course::Ground& Ground, const course::Flow& Flow)
{
    if (!FieldShown)
        return;
    // Rebuild only when what is wet has visibly changed: which reaches run, and levels to the centimetre.
    uint64 Key = genfield::mix(reinterpret_cast<uintptr_t>(&Ground));
    for (size_t R = 0; R < Flow.level.size(); ++R)
    {
        Key = genfield::mix(Key ^ uint64(Flow.wet(int32(R))));
        for (double Z : Flow.level[R])
            Key = genfield::mix(Key ^ uint64(int64(FMath::RoundToDouble(Z))));
    }
    for (double Z : Flow.pool)
        Key = genfield::mix(Key ^ uint64(int64(FMath::RoundToDouble(Z))));
    if (Key == SheetKey)
        return;
    SheetKey = Key;
    const genfield::Field& Field = *FieldShown;
    const genfield::Layout& L = Field.layout;
    // Lattice corners that can never carry water are found once per network and skipped after.
    if (CandidatesFor != &Ground)
    {
        CandidatesFor = &Ground;
        const int64 NX = L.patchesX * genfield::cellsPerPatch(L), NY = L.patchesY * genfield::cellsPerPatch(L);
        CandidateColumns = NX + 1;
        Candidates.Init(false, int32((NX + 1) * (NY + 1)));
        for (int64 Y = 0; Y <= NY; ++Y)
            for (int64 X = 0; X <= NX; ++X)
                Candidates[int32(Y * (NX + 1) + X)] = Ground.nearWater(genfield::latticeX(L, X), genfield::latticeY(L, Y));
    }
    Water->ClearAllMeshSections();
    UMaterialInterface* Surface = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Features/PineValley/Stream.Stream"));
    if (!Surface)
        Surface = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"));
    // Water answers once per lattice corner, then the sheet reads them back.
    struct FCorners
    {
        const genfield::Layout* L = nullptr;
        genfield::Region R;
        std::vector<stream::Water> At;
        stream::Water water(double X, double Y) const
        {
            const int64 I = int64(FMath::RoundToDouble((X - L->originX) / L->cell)) - R.x0;
            const int64 J = int64(FMath::RoundToDouble((Y - L->originY) / L->cell)) - R.y0;
            return At[size_t(J * (R.x1 - R.x0 + 1) + I)];
        }
    };
    int32 Section = 0, Triangles = 0;
    for (int32 J = 0; J < L.patchesY; ++J)
        for (int32 I = 0; I < L.patchesX; ++I)
        {
            FCorners Corners;
            Corners.L = &L;
            Corners.R = genfield::patchRegion(Field, I, J);
            for (int64 Y = Corners.R.y0; Y <= Corners.R.y1; ++Y)
                for (int64 X = Corners.R.x0; X <= Corners.R.x1; ++X)
                    Corners.At.push_back(Candidates[int32(Y * CandidateColumns + X)]
                                             ? Ground.sheetWater(genfield::latticeX(L, X), genfield::latticeY(L, Y), Flow)
                                             : stream::Water{});
            const std::vector<stream::WaterVertex> Sheet = stream::waterSheetOf(Corners, L, Corners.R);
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
    // The falls' curtain: a bowed sheet of white water from the lip to the pool, while the chute runs.
    const course::Falls& Fall = Ground.falls();
    if (Fall.fromReach >= 0 && Flow.wet(Fall.fromReach))
    {
        const double Top = Flow.level[size_t(Fall.fromReach)].back(), Bottom = Flow.pool[size_t(Fall.toPool)];
        const double Half = Fall.halfWidth * (0.6 + 0.4 * Flow.fill[size_t(Fall.fromReach)]);
        const FVector Across(-Fall.dirY, Fall.dirX, 0), Down(Fall.dirX, Fall.dirY, 0);
        const FVector Lip(Fall.lipX, Fall.lipY, Top), Foot(Fall.footX, Fall.footY, Bottom);
        TArray<FVector> V, N;
        TArray<int32> T;
        TArray<FColor> C;
        const int32 Rows = 6;
        for (int32 Row = 0; Row <= Rows; ++Row)
        {
            const float S = float(Row) / Rows;
            // Water leaves the lip forwards and falls in a curve onto the pool.
            const FVector Centre = FMath::Lerp(Lip, Foot, S) + Down * (30 * FMath::Sin(UE_PI * S));
            for (int32 Side : {-1, 1})
            {
                V.Add(Centre + Across * (Half * (1 + 0.3 * S) * Side));
                N.Add((-Down + FVector(0, 0, 0.3)).GetSafeNormal());
                C.Add(FColor(200, 225, 235, uint8(150 + 100 * S)));
            }
            if (Row > 0)
            {
                const int32 A = (Row - 1) * 2, B = Row * 2;
                T.Append({A, A + 1, B, B, A + 1, B + 1, A, B, A + 1, B, B + 1, A + 1}); // Both faces.
            }
        }
        Water->CreateMeshSection(Section, V, T, N, TArray<FVector2D>(), C, TArray<FProcMeshTangent>(), false);
        if (Surface)
            Water->SetMaterial(Section, Surface);
        ++Section;
    }
    UE_LOG(LogTemp, Display, TEXT("Watercourse water: %d sections, %d triangles"), Section, Triangles);
}

void AWatercourseWater::Voices(const course::Ground& Ground, const course::Flow& Flow)
{
    const std::vector<course::Voice> Now = Ground.voices(Flow);
    TSet<int32> Live;
    UWorld* World = GetWorld();
    const bool bAudible = FApp::CanEverRender() && World && World->GetNetMode() != NM_DedicatedServer;
    for (const course::Voice& Voice : Now)
    {
        // Keyed by kind and place, so a voice keeps playing while its channel stays wet.
        const int32 Key = int32(genfield::mix(uint64(Voice.kind) ^ (uint64(int64(Voice.x / 50)) << 8) ^ (uint64(int64(Voice.y / 50)) << 32)) & 0x7fffffff);
        Live.Add(Key);
        if (!bAudible)
            continue;
        if (TObjectPtr<UAudioComponent>* Found = Sounds.Find(Key); Found && *Found)
        {
            (*Found)->SetVolumeMultiplier(float(Voice.volume));
            (*Found)->SetPitchMultiplier(float(Voice.pitch));
            continue;
        }
        if (UAudioComponent* Audio = USoundscape::AddWater(World, FVector(Voice.x, Voice.y, Voice.z), float(Voice.radius), float(Voice.volume), float(Voice.pitch)))
        {
            Audio->bAutoDestroy = false;
            Sounds.Add(Key, Audio);
        }
    }
    // A channel that dried falls silent.
    for (auto It = Sounds.CreateIterator(); It; ++It)
        if (!Live.Contains(It.Key()))
        {
            if (It.Value())
            {
                It.Value()->Stop();
                It.Value()->DestroyComponent();
            }
            It.RemoveCurrent();
        }
    VoiceTotal = int32(Now.size());
}

void AWatercourseWater::EndPlay(const EEndPlayReason::Type Reason)
{
    for (auto& Pair : Sounds)
        if (Pair.Value)
        {
            Pair.Value->Stop();
            Pair.Value->DestroyComponent();
        }
    Sounds.Reset();
    Super::EndPlay(Reason);
}

void AWatercourseWater::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!FApp::CanEverRender() || !Shown)
        return;
    Clock += DeltaSeconds;
    const float Time = Clock;
    TArray<FTransform> PuffT, RingT, DropT;
    for (const course::Effect& E : Effects)
    {
        const float H = WatercoursePhase(E);
        const FVector Base(E.x, E.y, E.z);
        const FVector Dir(E.dirX, E.dirY, 0);
        const float Yaw = FMath::RadiansToDegrees(FMath::Atan2(E.dirY, E.dirX));
        const float Strength = FMath::Clamp(float(E.strength), 0.f, 1.f);
        switch (E.kind)
        {
        case course::Effect::FoamStrand:
        {
            // A streak of foam drifting downstream with the current, swelling and thinning.
            const float P = FMath::Frac(Time / 1.6f + H);
            const float Swell = FMath::Sin(UE_PI * P) * (0.4f + 0.6f * Strength);
            PuffT.Emplace(FRotator(0, Yaw, 0), Base + Dir * ((P - 0.5f) * 70), FVector(1.4f, 0.32f, 0.1f) * float(E.size) * Swell);
            break;
        }
        case course::Effect::Mist:
            for (int32 K = 0; K < 6; ++K)
            {
                const float P = FMath::Frac(Time / 3.f + K / 6.f + H);
                const float A = 2 * UE_PI * (K / 6.f + H);
                const FVector At = Base + Dir * 25 + FVector(FMath::Cos(A) * 45, FMath::Sin(A) * 45, P * 140 - 30);
                PuffT.Emplace(FRotator(0, Yaw + K * 60, 0), At, FVector((0.6f + 1.2f * P) * (1 - P) * float(E.size)));
            }
            break;
        case course::Effect::Ripple:
        {
            const float P = FMath::Frac(Time / 2.f + H);
            const float S = (0.3f + 1.4f * P) * float(E.size) * (1 - P * P) * (0.5f + 0.5f * Strength);
            RingT.Emplace(FRotator::ZeroRotator, Base + Dir * (P * 45), FVector(S, S, 1));
            break;
        }
        case course::Effect::Eddy:
            for (int32 K = 0; K < 2; ++K)
            {
                // Two rings circling a slow vortex.
                const float A = Time * 1.4f + K * UE_PI + H * 6;
                const float S = (0.5f + 0.25f * FMath::Sin(Time * 2 + K)) * float(E.size);
                RingT.Emplace(FRotator::ZeroRotator, Base + FVector(FMath::Cos(A), FMath::Sin(A), 0) * 28, FVector(S, S, 1));
            }
            break;
        case course::Effect::SplashFan:
            for (int32 K = 0; K < 10; ++K)
            {
                // Droplets thrown out in a fan from the foot of the falls.
                const float P = FMath::Frac(Time / 0.8f + K / 10.f + H);
                const float A = FMath::DegreesToRadians(Yaw + (K / 9.f - 0.5f) * 120);
                const FVector Out(FMath::Cos(A), FMath::Sin(A), 0);
                const FVector At = Base + Out * (30 + 110 * P * float(E.size)) + FVector(0, 0, 150 * P * (1 - P) * (0.5f + 0.5f * Strength));
                DropT.Emplace(FRotator(0, Yaw, 0), At, FVector(0.7f * (1 - 0.5f * P)));
            }
            break;
        }
    }
    // Wakes: a ring behind each horse moving through water, along its motion against the current.
    const UWatercourseFeature* Feature = GetWorld()->GetSubsystem<UWatercourseFeature>();
    if (Feature && Feature->IsReady())
        for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        {
            const FVector At = It->GetActorLocation();
            const stream::Water W = Feature->WaterAt(At);
            const FVector Velocity = It->GetVelocity();
            const course::Ground::Wake Wake = course::Ground::wake(W, Velocity.X, Velocity.Y);
            float& Beat = Wakes.FindOrAdd(*It);
            Beat += DeltaSeconds;
            if (!Wake.on || Beat < 0.3f)
                continue;
            Beat = 0;
            const FVector Behind(Wake.dirX, Wake.dirY, 0);
            const FWakeRing Ring{FVector(At.X, At.Y, W.level + 1) + Behind * 60, Behind * 40 * float(Wake.strength) + FVector(W.currentX, W.currentY, 0) * W.speed * 0.5f, 0};
            if (WakeRings.Num() < 16)
                WakeRings.Add(Ring);
            else
                WakeRings[int32(Clock * 30) % 16] = Ring;
        }
    for (FWakeRing& Ring : WakeRings)
    {
        Ring.Age += DeltaSeconds;
        Ring.Location += Ring.Drift * DeltaSeconds;
        const float Life = Ring.Age / 1.2f;
        RingT.Add(Life < 1 ? FTransform(FQuat::Identity, Ring.Location, FVector((0.5f + 1.6f * Life) * (1 - Life * Life), (0.5f + 1.6f * Life) * (1 - Life * Life), 1))
                           : WatercourseHidden);
    }
    WakeRings.RemoveAll([](const FWakeRing& R) { return R.Age > 1.2f; });
    auto Push = [](UInstancedStaticMeshComponent* B, TArray<FTransform>& Ts) {
        const int32 Count = B->GetInstanceCount();
        if (!B->GetStaticMesh() || Count == 0)
            return;
        const int32 Used = FMath::Min(Ts.Num(), Count);
        Ts.SetNum(Count, EAllowShrinking::No);
        for (int32 K = Used; K < Count; ++K)
            Ts[K] = WatercourseHidden;
        B->BatchUpdateInstancesTransforms(0, Ts, true, true, true);
    };
    Push(Foam, PuffT);
    Push(Rings, RingT);
    Push(Drops, DropT);
}

// ---------------------------------------------------------------------------------------------

void UWatercourseFeature::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    FString List;
    FParse::Value(FCommandLine::Get(), TEXT("PastureFeatures="), List, false);
    if (IsListed(List, TEXT("StreamFord")))
    {
        // Both carve the field's ground; one network at a time.
        bExclusive = false;
        UE_LOG(LogTemp, Error, TEXT("Watercourse and StreamFord both carve the field; enable one. Watercourse stays off."));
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
        UE_LOG(LogTemp, Warning, TEXT("Watercourse needs -PastureFeatures=GenerationField as well"));
}

void UWatercourseFeature::Deinitialize()
{
    if (bExclusive)
        if (UGenerationFieldFeature* Field = GetWorld() ? GetWorld()->GetSubsystem<UGenerationFieldFeature>() : nullptr)
            Field->SetSource(Previous);
    Previous = {};
    Super::Deinitialize();
}

void UWatercourseFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    bServer = World.GetNetMode() != NM_Client;
    if (!bServer || !bExclusive)
        return;
    FActorSpawnParameters Params;
    Params.bDeferConstruction = true;
    auto* Spawned = World.SpawnActor<AWatercourse>(AWatercourse::StaticClass(), FTransform::Identity, Params);
    if (!Spawned)
        return;
    Spawned->Configure(WatercourseArt::FromCommandLine(FCommandLine::Get()));
    Definition = Spawned;
    Spawned->FinishSpawning(FTransform::Identity);
}

void UWatercourseFeature::SetRequest(const WatercourseArt::FRequest& InRequest)
{
    if (!bExclusive)
        return;
    const bool bSame = bHasRequest && Request.Seed == InRequest.Seed && Request.Season == InRequest.Season && Request.bClosed == InRequest.bClosed;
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

bool UWatercourseFeature::Fill(genfield::Field& Next)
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
    const course::Hydrology Hydrology = WatercourseArt::HydrologyFor(Next, Request, GetWorld());
    course::Design Design;
    Design.seed = Request.Seed ? uint64(Request.Seed) : Next.seed; // Bends and phases only; the field keeps its seed.
    const course::Built Carved = course::build(Next, Hydrology, Design);
    BuiltOn = Next.ground.get();
    BuiltLayout = Layout;
    BuiltSeed = Next.seed;
    BuiltPatches = Patches;
    if (!Carved.ok())
    {
        if (!bRefusedLogged)
            UE_LOG(LogTemp, Error, TEXT("Watercourse refused: %s. The field keeps its ground without the network."), UTF8_TO_TCHAR(Carved.error.c_str()));
        bRefusedLogged = true;
        Built.reset();
        return true;
    }
    UE_LOG(LogTemp, Display, TEXT("Watercourse hydrology (%s): drainage (%.2f, %.2f), outlet %s, groundwater %.2f, rain %.3f, rock %.2f"),
           UTF8_TO_TCHAR(Hydrology.source.c_str()), Hydrology.dirX, Hydrology.dirY, Hydrology.outlet ? TEXT("yes") : TEXT("no"),
           Hydrology.groundwater, Hydrology.meanRain, Hydrology.rock.hardness);
    Built = Carved.ground;
    Next.ground = Built;
    BuiltField = Next;
    bApplied = false;
    State = {};
    if (AGenerationField* Field = AGenerationField::Find(GetWorld()); Field && !bApplyQueued)
    {
        bApplyQueued = true;
        if (Field->IsBuilt())
        {
            // Fill runs inside the field's rebuild, before it drops the old build: ask on the next tick.
            TWeakObjectPtr<UWatercourseFeature> WeakThis(this);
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

void UWatercourseFeature::Applied(AGenerationField& Field)
{
    bApplyQueued = false;
    const genfield::Ground* Outer = Field.Definition().ground.get();
    if (Outer && Outer != Built.get() && Unwrap)
        Outer = Unwrap(*Outer); // Another slice wraps the network.
    if (!Built || Outer != Built.get())
        return; // Built without the network (refused), or replaced since.
    bApplied = true;
    BuiltField = Field.Definition();
    LocalGroundDigest = course::groundDigest(*Built);
    if (!Definition)
        Definition = AWatercourse::Find(GetWorld());
    if (Definition)
        Definition->BuildWalls(*Built);
    const course::Wetland& Marsh = Built->wetland();
    UE_LOG(LogTemp, Display, TEXT("Watercourse built on %s: %d reaches, %d pools, %d bog walls, lowest bed %.1f, falls lip %.1f, ground %016llx"),
           bServer ? TEXT("server") : TEXT("client"), int32(Built->reaches().size()), int32(Built->pools().size()),
           Definition ? Definition->WallCount() : 0, Built->lowestBed(), Built->falls().top, LocalGroundDigest);
    (void)Marsh;
    if (bServer && Definition)
        Definition->SetServerGroundDigest(LocalGroundDigest);
    if (GetWorld()->GetNetMode() != NM_DedicatedServer)
    {
        if (!WaterActor)
            WaterActor = GetWorld()->SpawnActor<AWatercourseWater>(AWatercourseWater::StaticClass(), FTransform::Identity);
        if (WaterActor)
            WaterActor->Build(*Built, BuiltField);
    }
    Replay(bServer ? (Definition ? Definition->GetClock().Step : Request.Step) : (bHasClock ? ServerClock.Step : Request.Step));
}

void UWatercourseFeature::Replay(int32 Step)
{
    if (!IsReady())
        return;
    Built->catchUp(State, Request.Season, Step);
    Flow = Built->flowOf(State);
    if (FlowFilter)
        FlowFilter(*Built, Flow);
    LocalStateDigest = course::stateDigest(*Built, State);
    if (bServer && Definition)
        Definition->Publish(State.step, LocalStateDigest);
    if (WaterActor)
        WaterActor->Show(*Built, Flow);
    int32 Wet = 0;
    for (double Fill : Flow.fill)
        Wet += Fill > 0;
    if (bServer && State.step % 20 == 0)
        UE_LOG(LogTemp, Display, TEXT("Watercourse step %d: %d wet reaches, state %016llx"), State.step, Wet, LocalStateDigest);
    if (!bServer && bHasClock && State.step == ServerClock.Step && LocalStateDigest != ServerClock.StateDigest)
        UE_LOG(LogTemp, Error, TEXT("Watercourse desync at step %d: this client %016llx, the server %016llx"), State.step, LocalStateDigest,
               ServerClock.StateDigest);
}

void UWatercourseFeature::AdvanceTo(int32 Step)
{
    if (bServer)
        Replay(Step);
}

void UWatercourseFeature::ServerGroundArrived(uint64 Digest)
{
    ServerGroundDigest = Digest;
    if (!bServer && bApplied && LocalGroundDigest != Digest)
        UE_LOG(LogTemp, Error, TEXT("Watercourse ground desync: this client %016llx, the server %016llx"), LocalGroundDigest, Digest);
}

void UWatercourseFeature::ClockArrived(const FWatercourseClock& InClock)
{
    ServerClock = InClock;
    bHasClock = true;
    if (!bServer)
        Replay(InClock.Step);
}

bool UWatercourseFeature::DigestsMatch() const
{
    if (bServer)
        return IsReady();
    return IsReady() && ServerGroundDigest != 0 && LocalGroundDigest == ServerGroundDigest && bHasClock && State.step == ServerClock.Step &&
           LocalStateDigest == ServerClock.StateDigest;
}

stream::Water UWatercourseFeature::WaterAt(const FVector& World) const
{
    if (!IsReady() || Flow.fill.empty())
        return {};
    return Built->water(World.X, World.Y, Flow);
}

course::Footing UWatercourseFeature::FootingAt(const FVector& World) const
{
    if (!IsReady() || Flow.fill.empty())
        return course::Footing::Firm;
    return Built->footing(World.X, World.Y, Flow);
}
