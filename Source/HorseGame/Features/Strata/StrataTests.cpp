#include "Features/Strata/StrataActor.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Features/RockCover/RockCoverActor.h"
#include "Misc/AutomationTest.h"
#include "Net/UnrealNetwork.h"

#if WITH_DEV_AUTOMATION_TESTS
// The engine build runs the same calls as Tools/Strata/tests.cpp through the module that ships
// them, plus the adapter's own translation. Each test names the bug it catches.

namespace
{
genfield::Field StrataTestField(bool bFlat, int32 X, int32 Y)
{
    genfield::Field F;
    F.preset = bFlat ? genfield::Preset::Flat : genfield::Preset::Hill;
    F.layout.patchesX = X, F.layout.patchesY = Y;
    return F;
}
} // namespace

// Bug: the server flags do not reach the fault scene, or the scene's step is not the throw.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStrataFaultSceneTest, "HorseGame.Strata.FaultSceneStepIsTheThrow",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FStrataFaultSceneTest::RunTest(const FString& Parameters)
{
    const StrataArt::FRequest Request = StrataArt::FromCommandLine(TEXT("-StrataFault -StrataThrow=120 -StrataRock=Shale"));
    TestTrue(TEXT("-StrataFault"), Request.bFault);
    TestEqual(TEXT("-StrataThrow"), Request.Throw, 120.f);
    TestEqual(TEXT("-StrataRock"), int32(Request.Rock), int32(strata::Rock::Shale));
    TestEqual(TEXT("Throw is clamped"), StrataArt::FromCommandLine(TEXT("-StrataThrow=9000")).Throw, 250.f);
    const genfield::Field Field = StrataTestField(true, 3, 2);
    const strata::History H = StrataArt::HistoryFor(Field, Request, nullptr, 0, 0, 0);
    const strata::Design D = StrataArt::DesignFor(H, Field.layout, Request);
    TestTrue(TEXT("The scene is a fixed fault"), D.fixedFault);
    TestEqual(TEXT("The scene keeps its granite block whatever -StrataRock says"), int32(H.rock), int32(strata::Rock::Granite));
    const genfield::Field W = strata::wrap(Field, H, D, 0, 0, true);
    const double X = Field.layout.originX + strata::kSceneScarpU, Y = Field.layout.originY + genfield::detail::pathCentre(Field.layout, strata::kSceneScarpU);
    const double Step = genfield::surfaceHeight(W, X - 300, Y) - genfield::surfaceHeight(W, X + 300, Y);
    TestTrue(FString::Printf(TEXT("Step %.2f equals the throw 120"), Step), FMath::Abs(Step - 120) < 1e-6);
    const auto& G = static_cast<const strata::Ground&>(*W.ground);
    TestEqual(TEXT("The scarp classifies as a fault scarp"), int32(G.at(X, Y).landform), int32(strata::Landform::FaultScarp));
    return true;
}

// Bug: on planet ground the adapter reads the wrong site, or ignores -StrataRock.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStrataPlanetHistoryTest, "HorseGame.Strata.PlanetHistoryUnderTheFraming",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FStrataPlanetHistoryTest::RunTest(const FString& Parameters)
{
    const planetground::Snapshot Snap = planetground::simulate(75, 4, 240);
    const planetground::Anchor A = planetground::temperate(Snap);
    const planetground::Placed Placed = planetground::place(Snap, A);
    if (!TestTrue(TEXT("Seed 75 places"), Placed.ok()))
        return false;
    const genfield::Field Arena = planetground::toArena(Placed.field);
    const auto& Framed = static_cast<const planetground::ArenaGround&>(*Arena.ground);
    const double Dx = Framed.planetX(0), Dy = Framed.planetY(0);
    StrataArt::FRequest Request;
    const strata::History H = StrataArt::HistoryFor(Arena, Request, &Snap, A.face, Arena.layout.originX + Dx, Arena.layout.originY + Dy);
    TestTrue(TEXT("The same site as reading the placed field"),
             H == strata::fromPlanet(Snap, A.face, Placed.field.layout.originX, Placed.field.layout.originY));
    TestEqual(TEXT("Seed 75's temperate site is granite"), int32(H.rock), int32(strata::Rock::Granite));
    TestEqual(TEXT("near a convergent boundary"), int32(H.boundary), int32(strata::Boundary::Convergent));
    Request.Rock = uint8(strata::Rock::Sandstone);
    TestEqual(TEXT("-StrataRock overrides the rock"), int32(StrataArt::HistoryFor(Arena, Request, &Snap, A.face, Arena.layout.originX + Dx,
                                                                                   Arena.layout.originY + Dy).rock),
              int32(strata::Rock::Sandstone));
    // The arena framing never dips under the floor.
    const genfield::Field W = strata::wrap(Arena, H, strata::design(H), Dx, Dy, true);
    double Lowest = 1e300;
    for (double Y = 0; Y <= 1000; Y += 50)
        for (double X = 0; X <= 2000; X += 50)
            Lowest = FMath::Min(Lowest, genfield::detail::height(W, W.layout.originX + X, W.layout.originY + Y));
    TestTrue(TEXT("Strata never dips under the arena floor"), Lowest >= W.layout.baseZ - 1e-9);
    return true;
}

// Bug: outcrop collision that does not match its footprint, or a visual that does not fill it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStrataOutcropShapesTest, "HorseGame.Strata.OutcropCollisionMatchesFootprint",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FStrataOutcropShapesTest::RunTest(const FString& Parameters)
{
    strata::Outcrop O;
    O.x = 100, O.y = 200, O.z = 10, O.yaw = 33, O.halfLength = 150, O.halfWidth = 40, O.height = 70;
    O.look.section = strata::Section::Layered;
    O.look.roll = 20;
    FVector Extent;
    const FTransform Box = StrataArt::OutcropCollision(O, Extent);
    TestTrue(TEXT("Half extents"), Extent.Equals(FVector(150, 40, 35)));
    TestTrue(TEXT("Stands on its base"), Box.GetLocation().Equals(FVector(100, 200, 45)));
    TestTrue(TEXT("Upright, turned by yaw"), FMath::IsNearlyEqual(Box.Rotator().Yaw, 33.f, 1e-3f) && FMath::IsNearlyZero(Box.Rotator().Roll, 1e-3f));
    const FTransform Visual = StrataArt::OutcropVisual(O);
    const rocks::Size M = rocks::kModelled[rocks::Ledge];
    TestTrue(TEXT("The ledge mesh fills the box"), Visual.GetScale3D().Equals(FVector(300 / M.x, 80 / M.y, 70 / M.z), 1e-4));
    TestTrue(TEXT("The visual tilts with the dip"), FMath::IsNearlyEqual(Visual.Rotator().Roll, 20.f, 1e-2f));
    strata::Look L;
    L.mesh = rocks::Slate, L.worn = true;
    TestEqual(TEXT("RockCover's mesh names"), RockCoverArt::MeshPath(StrataArt::MeshStone(rocks::Cobble, L)),
              FString(TEXT("/Game/Features/RockCover/SM_Rock_Cobble_Worn_Slate.SM_Rock_Cobble_Worn_Slate")));
    return true;
}

// Bug: drawn stone that collides. Test clients run with -nullrhi and draw none, so the probe cannot
// see this; the adapter configures every batch through RockCoverArt::ConfigureBatch.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStrataLooseStoneTest, "HorseGame.Strata.LooseStoneNeverBlocks",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FStrataLooseStoneTest::RunTest(const FString& Parameters)
{
    UInstancedStaticMeshComponent* Batch = NewObject<UInstancedStaticMeshComponent>();
    RockCoverArt::ConfigureBatch(*Batch);
    TestEqual(TEXT("Batches never collide"), int32(Batch->GetCollisionEnabled()), int32(ECollisionEnabled::NoCollision));
    // Every loose piece #68 places under a strata preset is decorative and below a step.
    const genfield::Field Field = StrataTestField(false, 2, 1);
    const strata::History H = strata::authored(strata::Rock::Shale, strata::Boundary::Convergent, 200, 30, 4);
    const genfield::Field W = strata::wrap(Field, H, strata::design(H), 0, 0, true);
    const auto& G = static_cast<const strata::Ground&>(*W.ground);
    int32 Loose = 0, Bad = 0;
    for (int32 I = 0; I < 2; ++I)
    {
        const strata::PatchCover C = strata::cover(W, G, strata::stonePreset(H.rock, G.design()), {I, 0});
        TestTrue(TEXT("Cover plans"), C.ok());
        for (const strata::Piece& P : C.pieces)
            if (!P.solid)
                ++Loose, Bad += P.shape == rocks::Boulder || P.shape == rocks::Ledge || P.height > 35;
    }
    TestTrue(FString::Printf(TEXT("%d loose stones, %d too big"), Loose, Bad), Loose > 20 && Bad == 0);
    return true;
}

// Bug: the request replicating every frame, or either digest not replicating at all.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStrataReplicationTest, "HorseGame.Strata.SiteReplicatesOnce",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FStrataReplicationTest::RunTest(const FString& Parameters)
{
    AStrataSite::StaticClass()->SetUpRuntimeReplicationData();
    TArray<FLifetimeProperty> Props;
    GetDefault<AStrataSite>()->GetLifetimeReplicatedProps(Props);
    int32 Initial = 0, Always = 0;
    for (const FLifetimeProperty& P : Props)
    {
        const FProperty* Prop = AStrataSite::StaticClass()->ClassReps[P.RepIndex].Property;
        if (Prop->GetOwnerClass() != AStrataSite::StaticClass())
            continue;
        (P.Condition == COND_InitialOnly ? Initial : Always) += 1;
    }
    TestEqual(TEXT("Rock, salt, fault and throw replicate once"), Initial, 4);
    TestEqual(TEXT("The server's ground and solid digests replicate when they change"), Always, 2);
    return true;
}

#endif
