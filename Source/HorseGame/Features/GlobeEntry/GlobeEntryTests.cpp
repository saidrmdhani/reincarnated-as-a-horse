#include "Features/GlobeEntry/GlobeEntryActor.h"
#include "Features/GlobeEntry/GlobeEntryFord.h"
#include "Features/GroundStreaming/GroundStreamingActor.h"
#include "Misc/AutomationTest.h"

#include <algorithm>
#include <span>

#if WITH_DEV_AUTOMATION_TESTS
// The engine build runs the same calls as Tools/GlobeEntry/tests.cpp through the module that ships
// them, plus the adapter's command line and start slots.

namespace
{
struct FGlobeEntryTestWorld
{
    planetground::Snapshot Snap;
    globeentry::Region Region;
};

// One simulation per seed for the whole test run (about 250 ms each).
const FGlobeEntryTestWorld& GlobeEntryTestWorld(uint32 Seed)
{
    static TMap<uint32, TSharedPtr<FGlobeEntryTestWorld>> Cache;
    if (const TSharedPtr<FGlobeEntryTestWorld>* Found = Cache.Find(Seed))
        return **Found;
    auto World = MakeShared<FGlobeEntryTestWorld>();
    globeentry::Settings S;
    S.seed = Seed;
    World->Snap = planetground::simulate(Seed, S.depth, S.step);
    World->Region = globeentry::chooseRegion(World->Snap, S);
    return *Cache.Add(Seed, World);
}

TSet<FVector2f> GlobeEntryEdgePoints(const std::vector<genfield::Vertex>& Mesh)
{
    TSet<FVector2f> Out;
    for (const genfield::Vertex& V : Mesh)
        if (V.x == 0.0f)
            Out.Add(FVector2f(V.y, V.z));
    return Out;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGlobeEntryRegionChoice, "HorseGame.GlobeEntry.RegionIsDeterministicPerSeed",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FGlobeEntryRegionChoice::RunTest(const FString& Parameters)
{
    const FGlobeEntryTestWorld& A = GlobeEntryTestWorld(73);
    const FGlobeEntryTestWorld& B = GlobeEntryTestWorld(74);
    if (!TestTrue(TEXT("Seed 73 has a region"), A.Region.ok()) || !TestTrue(TEXT("Seed 74 has a region"), B.Region.ok()))
        return false;
    // What a client does: rebuild from the replicated cell and edge on its own simulation.
    globeentry::Settings S;
    S.seed = 73;
    const planetground::Snapshot Again = planetground::simulate(73, S.depth, S.step);
    TestEqual(TEXT("A second simulation has the same world"), uint64(planetground::digest(Again)), uint64(planetground::digest(A.Snap)));
    const globeentry::Region Client = globeentry::regionAt(Again, S, A.Region.cell, A.Region.edge);
    TestTrue(TEXT("The client rebuilds the region"), Client.ok());
    TestEqual(TEXT("The client's region matches the server's"), uint64(globeentry::digest(Client)), uint64(globeentry::digest(A.Region)));
    TestEqual(TEXT("Choosing again picks the same cell"), globeentry::chooseRegion(Again, S).cell, A.Region.cell);
    TestTrue(TEXT("Another seed picks another region"), globeentry::digest(B.Region) != globeentry::digest(A.Region));
    const planet::Cell& C = A.Snap.world->cells[size_t(A.Region.cell)];
    TestTrue(TEXT("The cell drains to the sea and collects from upstream"), C.down >= 0 && C.area >= 2);
    TestFalse(TEXT("A bad edge is refused"), globeentry::regionAt(A.Snap, S, A.Region.cell, 99).ok());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGlobeEntryEdge, "HorseGame.GlobeEntry.FaceEdgeIsContinuousAtMixedDetail",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FGlobeEntryEdge::RunTest(const FString& Parameters)
{
    const globeentry::Region& R = GlobeEntryTestWorld(73).Region;
    if (!TestTrue(TEXT("Region"), R.ok()))
        return false;
    const genfield::Field F = globeentry::fieldFor(R);
    TestEqual(TEXT("Before the edge is face a"), R.ground->faceAt(-5, 0), R.faces.a);
    TestEqual(TEXT("After the edge is face b"), R.ground->faceAt(5, 0), R.faces.b);
    for (int64 TY = -1; TY <= 0; ++TY)
    {
        const TSet<FVector2f> Before = GlobeEntryEdgePoints(genfield::build(F, genfield::patchRegion(F, -1, TY)).vertices);
        TestEqual(TEXT("Every lattice point on the edge"), Before.Num(), int32(genfield::cellsPerPatch(F.layout)) + 1);
        for (int32 Level = 0; Level <= streaming::kMaxLevel; ++Level)
        {
            const TSet<FVector2f> After = GlobeEntryEdgePoints(streaming::visualMesh(F, {0, TY}, Level));
            TestEqual(FString::Printf(TEXT("Edge points differing against detail %d"), Level),
                      Before.Difference(After).Num() + After.Difference(Before).Num(), 0);
        }
    }
    // The slope just before and just after the edge agrees as closely as anywhere else nearby.
    double Worst = 0;
    for (double Y = -1000; Y <= 1000; Y += 100)
    {
        auto Slope = [&](double X) { return (R.ground->height(X + 2, Y) - R.ground->height(X - 2, Y)) / 4; };
        Worst = FMath::Max(Worst, FMath::Abs(Slope(2) - Slope(-2)));
    }
    TestTrue(FString::Printf(TEXT("Slope jump across the edge %.4f under 0.02"), Worst), Worst < 0.02);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGlobeEntryStarts, "HorseGame.GlobeEntry.StartsAreDryAndFlat",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FGlobeEntryStarts::RunTest(const FString& Parameters)
{
    const globeentry::Region& R = GlobeEntryTestWorld(73).Region;
    if (!TestTrue(TEXT("Region"), R.ok()) || !TestEqual(TEXT("Four starts"), int32(R.starts.size()), int32(globeentry::kStartCount)))
        return false;
    const genfield::Field F = globeentry::fieldFor(R);
    for (int32 Slot = 0; Slot < int32(R.starts.size()); ++Slot)
    {
        const globeentry::Start* Start = GlobeEntryArt::StartFor(R, Slot);
        if (!TestNotNull(TEXT("Valid slot returns a start"), Start))
            return false;
        const globeentry::Start& S = *Start;
        TestTrue(TEXT("Above the sea"), R.ground->readout(S.x, S.y).elevation >= globeentry::kDryElevation);
        TestTrue(TEXT("Flat and dry"), globeentry::flatAndDry(F, S.x, S.y));
        TestEqual(TEXT("On face a"), R.ground->faceAt(S.x, S.y), R.faces.a);
        for (int32 Prior = 0; Prior < Slot; ++Prior)
            TestTrue(TEXT("Room between horses"), FVector2D::Distance({S.x, S.y}, {R.starts[Prior].x, R.starts[Prior].y}) >= 400);
    }
    TestNull(TEXT("Unassigned slot"), GlobeEntryArt::StartFor(R, INDEX_NONE));
    TestNull(TEXT("No synthetic start beyond the validated slots"), GlobeEntryArt::StartFor(R, int32(R.starts.size())));
    TestEqual(TEXT("Route begins at the rear pair"), R.routeFrom, R.starts.back().x);
    TestTrue(TEXT("The route is dry and walkable"), globeentry::checkRoute(F, R.routeFrom, R.routeTo).empty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGlobeEntryFar, "HorseGame.GlobeEntry.FarFieldMatchesThePlanet",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FGlobeEntryFar::RunTest(const FString& Parameters)
{
    const FGlobeEntryTestWorld& W = GlobeEntryTestWorld(73);
    const globeentry::Region& R = W.Region;
    if (!TestTrue(TEXT("Region"), R.ok()))
        return false;
    const globeentry::Far Far = globeentry::farField(*R.ground, 0, 0);
    TArray<FVector> Vertices, Normals;
    TArray<int32> Triangles;
    TArray<FColor> Colours;
    GroundStreamingMesh::ToSection(Far.mesh, Vertices, Triangles, Normals, Colours);
    TestEqual(TEXT("One section vertex per far vertex"), Vertices.Num(), int32(Far.mesh.size()));
    // At a simulation cell's own direction the far field stands on that cell's elevation.
    const double Radius = globeentry::cmPerRadian(R.settings);
    int32 Cells = 0;
    for (int32 I = 0; I < W.Snap.world->size(); ++I)
    {
        const planet::V P = W.Snap.world->grid.points[size_t(I)];
        double X = 0, Y = 0;
        globeentry::chartOf(R.basis, Radius, P, X, Y);
        if (P.dot(R.basis.centre) < 0.9 || FMath::Sqrt(X * X + Y * Y) > globeentry::FarSpec().outer)
            continue;
        const double Expect = R.settings.lift + W.Snap.world->cells[size_t(I)].h * 100 * R.settings.scale.reliefScale - R.ground->datum();
        TestTrue(FString::Printf(TEXT("Cell %d at its elevation"), I), FMath::Abs(R.ground->broadHeight(X, Y) - Expect) < 0.01);
        ++Cells;
    }
    TestTrue(TEXT("Several cells within the far field"), Cells >= 3);
    for (const globeentry::FarPoint& P : Far.points)
        if (genfield::detail::height(globeentry::fieldFor(R), P.x, P.y) < P.z + P.sink - 1e-6)
            return TestTrue(TEXT("Near ground covers the far field"), false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGlobeEntryFlags, "HorseGame.GlobeEntry.CommandLine",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FGlobeEntryFlags::RunTest(const FString& Parameters)
{
    const GlobeEntryArt::FRequest Default = GlobeEntryArt::FromCommandLine(TEXT(""));
    TestEqual(TEXT("Default seed"), int32(Default.Settings.seed), 73);
    TestEqual(TEXT("Default radius"), Default.Settings.scale.radiusMetres, 40000.0);
    TestEqual(TEXT("No forced region"), Default.Cell, int32(INDEX_NONE));
    const GlobeEntryArt::FRequest Set = GlobeEntryArt::FromCommandLine(TEXT("-PlanetSeed=75 -PlanetDepth=9 -PlanetStep=300 -GlobeRadiusKm=12.3456 -GlobeRelief=3 -GlobeRegion=12,5"));
    TestEqual(TEXT("Seed"), int32(Set.Settings.seed), 75);
    TestEqual(TEXT("Depth is clamped"), Set.Settings.depth, 5);
    TestEqual(TEXT("Step"), Set.Settings.step, 300);
    TestEqual(TEXT("Radius rounds to 10 m"), Set.Settings.scale.radiusMetres, 12350.0);
    TestEqual(TEXT("Relief is clamped"), Set.Settings.scale.reliefScale, 1.0);
    TestEqual(TEXT("Forced cell"), Set.Cell, 12);
    TestEqual(TEXT("Forced edge"), Set.Edge, 5);
    TestTrue(TEXT("Parsed settings are valid"), globeentry::validate(Set.Settings).empty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGlobeEntryFordSurface, "HorseGame.GlobeEntry.FordAndHighTrail",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FGlobeEntryFordSurface::RunTest(const FString& Parameters)
{
    const globeentry::Region& Region = GlobeEntryTestWorld(73).Region;
    if (!TestTrue(TEXT("Region"), Region.ok()))
        return false;
    const stream::Built Open = globeentry::buildFord(Region, false, 0);
    const stream::Built Closed = globeentry::buildFord(Region, true, stream::kFloodMax);
    if (!TestTrue(UTF8_TO_TCHAR(Open.error.c_str()), Open.ok()) || !TestTrue(UTF8_TO_TCHAR(Closed.error.c_str()), Closed.ok()))
        return false;

    const genfield::Field Original = globeentry::fieldFor(Region);
    const genfield::Field Field = globeentry::fieldWithFord(Region, Open.ground);
    const genfield::Field Flooded = globeentry::fieldWithFord(Region, Closed.ground);
    TestEqual(TEXT("Flooding preserves edit identity"), Field.seed, Flooded.seed);
    TestEqual(TEXT("Carving preserves the region's edit identity"), Field.seed, Original.seed);
    TestTrue(TEXT("The ford is on the face boundary"),
             FMath::IsNearlyZero(Open.ground->fordX()) && FMath::IsNearlyZero(Open.ground->fordY()));
    const stream::Water Wade = Open.ground->water(0, 0), Flood = Closed.ground->water(0, 0);
    TestTrue(TEXT("Normal ford is wet and shallow"), Wade.wet && Wade.depth < Open.ground->design().wadeLimit);
    TestTrue(TEXT("Closed ford is too deep to wade"), Flood.wet && Flood.depth > Closed.ground->design().wadeLimit);
    for (const auto& P : Closed.ground->raisedRoute())
    {
        const stream::Water W = Closed.ground->water(P.x, P.y);
        if (W.wet || genfield::sample(Flooded, P.x, P.y).nz < globeentry::kMinWalkNz)
            return TestTrue(TEXT("High trail stays dry and walkable at full flood"), false);
    }
    for (const globeentry::Start& Start : Region.starts)
        TestEqual(TEXT("The ford leaves the regional starts untouched"), genfield::surfaceHeight(Field, Start.x, Start.y), Start.z);
    TestTrue(TEXT("The pale route continues past the water patch"), genfield::sample(Field, 3000, 0).path >= 0.9);

    const streaming::TileKey WaterOrigin = streaming::tileAt(Open.field, 0, 0);
    for (int64 Y : {-1, 0})
    {
        const auto Left = GlobeEntryEdgePoints(streaming::visualMesh(Field, {-1, Y}, 0));
        const auto Right = GlobeEntryEdgePoints(streaming::visualMesh(Field, {0, Y}, streaming::kMaxLevel));
        TestEqual(TEXT("Carved tiles share every mixed-detail vertex at the face edge"),
                  Left.Difference(Right).Num() + Right.Difference(Left).Num(), 0);
        auto WaterEdge = [&](int64 X) {
            TSet<FVector2f> Edge;
            const auto Patch = genfield::patchRegion(Open.field, WaterOrigin.x + X, WaterOrigin.y + Y);
            for (const auto& Vertex : stream::waterSheet(*Open.ground, Patch))
                if (Vertex.x == 0 && Vertex.depth > 0.5)
                    Edge.Add(FVector2f(Vertex.y, Vertex.z));
            return Edge;
        };
        const auto LeftWater = WaterEdge(-1), RightWater = WaterEdge(0);
        TestTrue(TEXT("Water reaches the face edge"), LeftWater.Num() > 0);
        TestEqual(TEXT("The water sheets share the same seam"), LeftWater.Difference(RightWater).Num() + RightWater.Difference(LeftWater).Num(), 0);
    }
    const stream::Built Before = globeentry::buildFord(Region, false, 0, -240);
    const stream::Built After = globeentry::buildFord(Region, false, 0, 240);
    if (!TestTrue(TEXT("Both shifted crossings are buildable"), Before.ok() && After.ok()))
        return false;
    TestNotEqual(TEXT("Ford shift crosses a real tile boundary"),
                 streaming::tileAt(Field, 0, Before.ground->fordY()).y,
                 streaming::tileAt(Field, 0, After.ground->fordY()).y);
    for (const stream::Built* Built : {&Before, &After})
    {
        const genfield::Field Shifted = globeentry::fieldWithFord(Region, Built->ground);
        const double Y = Built->ground->fordY();
        const streaming::TileKey Key = streaming::tileAt(Shifted, 0, Y);
        const streaming::TileKey Other{Key.x - 1, Key.y};
        const auto LeftFirst = streaming::visualMesh(Shifted, Other, 0);
        const auto RightSecond = streaming::visualMesh(Shifted, Key, 0);
        const auto RightFirst = streaming::visualMesh(Shifted, Key, 0);
        const auto LeftSecond = streaming::visualMesh(Shifted, Other, 0);
        auto SamePaint = [](const auto& A, const auto& B) {
            return A.size() == B.size() && std::equal(A.begin(), A.end(), B.begin(), [](const auto& V, const auto& W) {
                return V.colour == W.colour && V.z == W.z;
            });
        };
        TestTrue(TEXT("Tile build order preserves bank paint and height"),
                 SamePaint(LeftFirst, LeftSecond) && SamePaint(RightFirst, RightSecond));
        const auto AtFord = genfield::sample(Shifted, 0, Y);
        TestTrue(TEXT("Wetness and gravel move to the new ford"),
                 AtFord.wetness > 0.99 && Built->ground->materials(0, Y).gravel > 0.99);
        bool bClear = true;
        int32 BoulderCount = 0;
        for (int64 TileY = -2; TileY < 2; ++TileY)
            for (int64 TileX = -2; TileX < 2; ++TileX)
                for (const streaming::Boulder& Boulder : streaming::boulders(Shifted, {TileX, TileY}))
                {
                    ++BoulderCount;
                    for (int32 Sample = 0; Sample < 16; ++Sample)
                    {
                        const double Angle = Sample * UE_DOUBLE_PI / 8;
                        const double X = Boulder.x + 1.31 * Boulder.radius * FMath::Cos(Angle);
                        const double YAt = Boulder.y + 1.31 * Boulder.radius * FMath::Sin(Angle);
                        bClear &= !Built->ground->water(X, YAt).wet && genfield::sample(Shifted, X, YAt).path < 0.3;
                    }
                }
        TestTrue(TEXT("Streamed solids leave the shifted water and riding surfaces clear"), BoulderCount > 0 && bClear);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGlobeEntryDrainageReplay, "HorseGame.GlobeEntry.DrainageReplay",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FGlobeEntryDrainageReplay::RunTest(const FString& Parameters)
{
    // The controlled #33 watershed is independent of the first region's art and starting seed.
    constexpr int32 SourceCell = 384;
    constexpr int32 QuakeCell = 1496;
    const planetground::Snapshot Before = planetground::simulate(73, 4, 874);
    planet::World After = *Before.world;
    const size_t PreviousEventCount = After.events.size();
    After.tick();
    TestEqual(TEXT("Advanced exactly one step"), After.step, 875);

    const auto NewEvents = std::span(After.events).subspan(PreviousEventCount);
    TestTrue(TEXT("The new event is a quake at cell 1496"), std::ranges::any_of(NewEvents, [](const planet::Event& Event) {
        return Event.cell == QuakeCell && FCStringAnsi::Strcmp(Event.kind, "quake") == 0;
    }));
    const double HeightChange = After.cells[QuakeCell].h - Before.world->cells[QuakeCell].h;
    TestTrue(FString::Printf(TEXT("Quake lowers cell 1496 by about 550 m (%.3f m)"), HeightChange),
             FMath::IsNearlyEqual(HeightChange, -550., 1.));

    auto TraceDrainage = [](const planet::World& World) {
        TArray<int32> Route;
        TSet<int32> Visited;
        for (int32 Cell = SourceCell; Cell >= 0 && Cell < World.size() && !Visited.Contains(Cell); Cell = World.cells[Cell].down)
        {
            Route.Add(Cell);
            Visited.Add(Cell);
        }
        return Route;
    };
    const TArray<int32> OldRoute = TraceDrainage(*Before.world);
    const TArray<int32> NewRoute = TraceDrainage(After);
    TestTrue(TEXT("The route from 384 changes"), OldRoute != NewRoute);
    TestFalse(TEXT("The old route bypasses the quake cell"), OldRoute.Contains(QuakeCell));
    TestTrue(TEXT("The new route reaches the quake cell"), NewRoute.Contains(QuakeCell));
    return true;
}

#endif
