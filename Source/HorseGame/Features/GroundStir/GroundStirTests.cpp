#include "Engine/StaticMesh.h"
#include "Features/GroundStir/GroundStir.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGroundStirAssets, "HorseGame.GroundStir.Assets",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGroundStirAssets::RunTest(const FString&)
{
    const auto* Feature = GetDefault<UGroundStirFeature>();
    TestEqual(TEXT("One mesh for each kind"), Feature->Pieces.Num(), int32(stir::Kind::Count));
    for (int32 K = 0; K < Feature->Pieces.Num(); ++K)
    {
        const UStaticMesh* Mesh = Feature->Pieces[K];
        if (!TestNotNull(TEXT("Piece"), Mesh))
            continue;
        const UMaterialInterface* Paint = Mesh->GetMaterial(0);
        TestTrue(TEXT("Painted"), Paint && Paint->GetName() == TEXT("Litter"));
        // The rules roll a capsule along X, so the drawn piece has to fill about the same space.
        const stir::Form Form = stir::form(stir::Kind(K));
        const FVector Size = Mesh->GetBounds().BoxExtent;
        const double Long = Size.X / (Form.radius + Form.half), Thick = Size.Z / Form.radius;
        const FString What = FString::Printf(TEXT("%s is drawn %.2f as long and %.2f as thick as it rolls"), *Mesh->GetName(), Long, Thick);
        AddInfo(What);
        TestTrue(What, Long > .7 && Long < 1.6 && Thick > .5 && Thick < 1.6);
    }
    TestNotNull(TEXT("Dust"), Feature->Billow.Get());
    TestNotNull(TEXT("Furrow"), Feature->Furrow.Get());
    return true;
}

#endif
