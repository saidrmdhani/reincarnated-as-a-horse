#include "Engine/StaticMesh.h"
#include "Features/MeadowLife/MeadowLife.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeadowLifeAssets, "HorseGame.MeadowLife.Assets",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeadowLifeAssets::RunTest(const FString&)
{
    const auto* Feature = GetDefault<UMeadowLifeFeature>();
    TestEqual(TEXT("One mesh for each part"), Feature->Parts.Num(), int32(meadow::MeshCount));
    for (int32 I = 0; I < Feature->Parts.Num(); ++I)
    {
        const UStaticMesh* Mesh = Feature->Parts[I];
        if (!TestNotNull(FString::Printf(TEXT("Part %d"), I), Mesh))
            continue;
        const UMaterialInterface* Paint = Mesh->GetMaterial(0);
        TestTrue(Mesh->GetName() + TEXT(" is painted"), Paint && Paint->GetName() == TEXT("Creature"));
    }
    // The rules hang a leg from its joint and stretch it to the ground, so the drawn one has to reach.
    const auto Low = [&](meadow::Mesh Part) { return Feature->Parts[Part] ? Feature->Parts[Part]->GetBoundingBox().Min.Z : 0; };
    TestEqual(TEXT("A bird's toes"), Low(meadow::BirdLeg), -meadow::kBirdLeg, .4);
    TestEqual(TEXT("A hare's paw"), Low(meadow::HareForeleg), -13., .6);
    TestEqual(TEXT("A hare's hind foot"), Low(meadow::HareHindleg), -9., .6);
    // Exported facing +X, with left on the left.
    if (const UStaticMesh* Wing = Feature->Parts[meadow::BirdWingL])
        TestTrue(TEXT("The left wing opens to the left"), Wing->GetBoundingBox().GetCenter().Y < -2);
    if (const UStaticMesh* Head = Feature->Parts[meadow::BirdHead])
        TestTrue(TEXT("The beak points ahead"), Head->GetBoundingBox().Max.X > 4);
    for (const USoundBase* Take : Feature->Flutters)
        TestNotNull(TEXT("Wingbeats"), Take);
    return true;
}

#endif
