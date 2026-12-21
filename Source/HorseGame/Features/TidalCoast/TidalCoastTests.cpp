#include "Features/TidalCoast/TidalCoastActor.h"
#include "Misc/AutomationTest.h"
#include "Net/UnrealNetwork.h"
#include "ProceduralMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
// The engine build runs the acceptance checks from Tools/TidalCoast/tests.cpp through the module that
// ships them, plus the adapter's own translation and replication. Each names the bug it catches.

namespace
{
std::shared_ptr<const coast::Ground> TidalCoastTestCoast(int32 X = 4, int32 Y = 4)
{
    genfield::Field F;
    F.layout.patchesX = X, F.layout.patchesY = Y;
    return coast::build(F, coast::authored()).ground;
}
} // namespace

// Opposite sides of a cube edge at high and low water: the same beach submerges for both players.
// Catches a tide or sea level read from face coordinates instead of the point on the sphere.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTidalCoastCubeEdgeTest, "HorseGame.TidalCoast.SameBeachSubmergesAcrossACubeEdge",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTidalCoastCubeEdgeTest::RunTest(const FString& Parameters)
{
    const planetground::Snapshot Snap = planetground::simulate(74, 4, 240);
    const planetground::Scale Scale;
    const double S = planetground::cmPerFaceUnit(Scale);
    const planetground::Ground G0(Snap, 0, Scale, 2, S, 0), G1(Snap, 1, Scale, 2, 0, S);
    const coast::Sky Sky = coast::skyOf(Snap.world->sky);
    double CoastT = 2;
    for (double T = -0.95; T < 0.95 && CoastT > 1; T += 0.0005)
        if ((G0.height(S, T * S) < 2) != (G0.height(S, (T + 0.0005) * S) < 2))
            CoastT = T;
    if (!TestTrue(TEXT("Seed 74 has a coast on the face 0 / face 1 edge"), CoastT <= 1))
        return false;
    const coast::Tide Reference(Sky, planet::cube(0, 1, CoastT), 2);
    int32 Mismatches = 0, Flips = 0;
    for (int32 K = -200; K <= 200; ++K)
    {
        const double T = CoastT + K * 4000.0 / S;
        const double H0 = G0.height(S, T * S), H1 = G1.height(T * S, S);
        const coast::Tide T0(Sky, planet::cube(0, 1, T), 2), T1(Sky, planet::cube(1, T, 1), 2);
        for (int32 Step : {Reference.springHigh(), Reference.springLow()})
            Mismatches += (H0 < T0.level(Step)) != (H1 < T1.level(Step));
        Flips += (H0 < T0.level(Reference.springHigh())) != (H0 < T0.level(Reference.springLow()));
    }
    TestEqual(TEXT("The same points are under water on both faces at high and low water"), Mismatches, 0);
    TestTrue(TEXT("Some beach is covered at high water and bare at low water"), Flips > 0);
    return true;
}

// A late arrival sees the current tide; the low shortcut closes while the high route stays usable.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTidalCoastShortcutTest, "HorseGame.TidalCoast.ShortcutClosesHighRouteStaysDry",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTidalCoastShortcutTest::RunTest(const FString& Parameters)
{
    const auto G = TidalCoastTestCoast(), Late = TidalCoastTestCoast();
    if (!TestTrue(TEXT("4 x 4 builds"), G != nullptr) || !TestFalse(TEXT("2 x 1 is refused"), TidalCoastTestCoast(2, 1) != nullptr))
        return false;
    const coast::Tide& T = G->tide();
    TestTrue(TEXT("Closed at spring high water"), G->closedAt(T.springHigh()));
    TestFalse(TEXT("Open at spring low water"), G->closedAt(T.springLow()));
    // Catches a clock a late joiner cannot rebuild from the step alone.
    for (int32 Step : {0, 99, 1234, T.springHigh()})
        TestEqual(TEXT("A late joiner's tide digest matches"), coast::tideDigest(*Late, Step), coast::tideDigest(*G, Step));
    // Catches a high route that floods at spring high water.
    const coast::Line High = G->highRoute();
    double Clear = 1e300;
    for (size_t K = 0; K + 1 < High.p.size(); ++K)
        for (int32 U = 0; U <= 10; ++U)
        {
            const double X = genfield::detail::lerp(High.p[K].x, High.p[K + 1].x, U / 10.0), Y = genfield::detail::lerp(High.p[K].y, High.p[K + 1].y, U / 10.0);
            Clear = FMath::Min(Clear, G->height(X, Y) - T.highest());
        }
    TestTrue(FString::Printf(TEXT("The high route stays %.0f cm above spring high water"), Clear), Clear > 30);
    return true;
}

// No phantom water collision: closure walls only over water while on, rim walls only over water that
// never leaves or a real drop, and the water actor collides with nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTidalCoastWallsTest, "HorseGame.TidalCoast.NoPhantomWaterCollision",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTidalCoastWallsTest::RunTest(const FString& Parameters)
{
    const auto G = TidalCoastTestCoast();
    if (!TestTrue(TEXT("4 x 4 builds"), G != nullptr))
        return false;
    const coast::Tide& T = G->tide();
    int32 Dry = 0;
    const double Level = T.highest();
    for (const coast::Wall& W : G->closureWalls())
    {
        const double Yaw = FMath::DegreesToRadians(W.yaw), Ux = FMath::Cos(Yaw), Uy = FMath::Sin(Yaw);
        for (int32 K = -2; K <= 2; ++K)
        {
            const double X = W.x + Ux * W.halfLength * K / 2.5, Y = W.y + Uy * W.halfLength * K / 2.5;
            const double Slope = FMath::Abs(G->height(X + 25 * Ux, Y + 25 * Uy) - G->height(X - 25 * Ux, Y - 25 * Uy)) / 50;
            Dry += G->height(X, Y) >= Level && Slope < 1;
        }
    }
    TestEqual(TEXT("Closure walls stand over water or a cliff face at spring high water"), Dry, 0);
    int32 Phantom = 0;
    for (const coast::Wall& W : G->rimWalls())
    {
        const double Yaw = FMath::DegreesToRadians(W.yaw), Ux = FMath::Cos(Yaw), Uy = FMath::Sin(Yaw);
        bool bJustified = false;
        for (int32 K = -2; K <= 2; ++K)
        {
            const double X = W.x + Ux * W.halfLength * K / 2.5, Y = W.y + Uy * W.halfLength * K / 2.5;
            const stream::Water Low = G->water(X, Y, T.lowest());
            bJustified |= G->height(X, Y) - G->baseZ() > 60 || (Low.wet && Low.depth > 20);
        }
        Phantom += !bJustified;
    }
    TestEqual(TEXT("Rim walls stand over water that never leaves or a drop"), Phantom, 0);
    const ATidalCoastWater* Water = GetDefault<ATidalCoastWater>();
    TInlineComponentArray<UPrimitiveComponent*> Parts(Water);
    TestTrue(TEXT("The water actor has its sheet, dressing and breakers"), Parts.Num() >= 3);
    for (const UPrimitiveComponent* Part : Parts)
        TestEqual(FString::Printf(TEXT("%s has no collision"), *Part->GetName()), int32(Part->GetCollisionEnabled()), int32(ECollisionEnabled::NoCollision));
    return true;
}

// Wrack on the last high-water line; breakers face the shore; depth colours darken.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTidalCoastArtTest, "HorseGame.TidalCoast.WrackBreakersAndDepthColours",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTidalCoastArtTest::RunTest(const FString& Parameters)
{
    const auto G = TidalCoastTestCoast();
    if (!TestTrue(TEXT("4 x 4 builds"), G != nullptr))
        return false;
    const coast::Tide& T = G->tide();
    const int32 Step = T.springHigh() + 30;
    int32 Wrack = 0, Off = 0;
    for (const coast::Item& It : G->items(Step))
        if (It.kind == coast::Item::Wrack)
            ++Wrack, Off += FMath::Abs(G->builtHeight(It.x, It.y) - T.lastHigh(Step)) > 8;
    TestTrue(TEXT("Wrack lies along the beach"), Wrack > 20);
    TestEqual(TEXT("Every wrack item is on the last high-water line"), Off, 0);
    int32 Breakers = 0, WrongWay = 0;
    for (const coast::Surf& S : G->surf(T.level(Step)))
        if (S.kind == coast::Surf::Breaker)
            ++Breakers, WrongWay += G->builtHeight(S.x + 80 * S.dirX, S.y + 80 * S.dirY) <= G->builtHeight(S.x - 80 * S.dirX, S.y - 80 * S.dirY);
    TestTrue(TEXT("The bay has breakers"), Breakers > 10);
    TestEqual(TEXT("Every breaker faces the shore"), WrongWay, 0);
    TestTrue(TEXT("Deep water is darker than the shallows"), coast::waterColour(200).g < coast::waterColour(20).g && coast::waterColour(200).r < coast::waterColour(20).r);
    // The section colours follow the depth colour.
    TArray<FVector> V, N;
    TArray<int32> Tri;
    TArray<FColor> C;
    TidalCoastArt::ToSection({{0, 0, 10, 150, 0}, {0, 0, 10, 5, 1}}, V, Tri, N, C);
    TestTrue(TEXT("The sheet's deep vertex is darker, its shallow one foamy"), C[0].G < C[1].G && C[1].A == 255 && C[0].A == 0);
    return true;
}

// The #39 query, the request and the replicated clock.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTidalCoastRequestTest, "HorseGame.TidalCoast.ReadingsRequestAndReplication",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTidalCoastRequestTest::RunTest(const FString& Parameters)
{
    const auto G = TidalCoastTestCoast();
    if (!TestTrue(TEXT("4 x 4 builds"), G != nullptr))
        return false;
    const int32 Step = G->tide().springHigh();
    const coast::P2 Sea = G->worldOf(1700, 900), Land = G->worldOf(-1200, 0);
    const coast::Reading R = G->readingAt(Sea.x, Sea.y, Step), D = G->readingAt(Land.x, Land.y, Step);
    TestTrue(TEXT("Open sea: wet, salt, never out, with surf"), R.wet && R.salinity == 1 && R.exposure == 0 && R.waveEnergy > 0);
    TestTrue(TEXT("Land: dry, fresh, always out, calm"), !D.wet && D.salinity == 0 && D.exposure == 1 && D.waveEnergy == 0);
    const TidalCoastArt::FRequest Q = TidalCoastArt::FromCommandLine(TEXT("-TidalCoastSeed=9 -TidalCoastStep=40 -TidalCoastRate=0.5 -TidalCoastAt=Low"));
    TestEqual(TEXT("Seed"), Q.Seed, 9u);
    TestEqual(TEXT("Step"), Q.Step, 40);
    TestEqual(TEXT("Rate"), Q.Rate, 0.5f);
    TestEqual(TEXT("At low water"), Q.At, -1);
    TestEqual(TEXT("At high water"), TidalCoastArt::FromCommandLine(TEXT("-TidalCoastAt=high")).At, 1);
    const TidalCoastArt::FRequest Clamped = TidalCoastArt::FromCommandLine(TEXT("-TidalCoastStep=-5 -TidalCoastRate=999"));
    TestTrue(TEXT("Out-of-range values clamp"), Clamped.Step == 0 && Clamped.Rate == 60.f);
    ATidalCoast::StaticClass()->SetUpRuntimeReplicationData();
    TArray<FLifetimeProperty> Props;
    GetDefault<ATidalCoast>()->GetLifetimeReplicatedProps(Props);
    auto ConditionOf = [&](const TCHAR* Name) {
        const FProperty* Property = FindFProperty<FProperty>(ATidalCoast::StaticClass(), Name);
        const FLifetimeProperty* Found = Property ? Props.FindByPredicate([&](const FLifetimeProperty& P) { return P.RepIndex == Property->RepIndex; }) : nullptr;
        return Found ? int32(Found->Condition) : -1;
    };
    TestEqual(TEXT("Seed replicates once"), ConditionOf(TEXT("Seed")), int32(COND_InitialOnly));
    TestEqual(TEXT("The clock replicates on every change"), ConditionOf(TEXT("Clock")), int32(COND_None));
    TestEqual(TEXT("The ground digest replicates"), ConditionOf(TEXT("ServerGroundDigest")), int32(COND_None));
    coast::Wall W;
    W.x = 10, W.y = 20, W.z = 30, W.yaw = 45, W.halfLength = 50;
    FVector Extent;
    const FTransform At = TidalCoastArt::WallTransform(W, Extent);
    TestTrue(TEXT("Wall transforms keep the plan's yaw and size"), At.GetLocation().Equals(FVector(10, 20, 30)) &&
                                                                       FMath::IsNearlyEqual(At.Rotator().Yaw, 45.0, 1e-3) && Extent.Equals(FVector(50, coast::kWallHalfWidth, coast::kWallHalfHeight)));
    return true;
}

#endif
