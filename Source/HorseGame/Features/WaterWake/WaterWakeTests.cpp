#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Features/WaterWake/WaterWake.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWaterWakeAssets, "HorseGame.WaterWake.Assets",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWaterWakeAssets::RunTest(const FString&)
{
    const auto* Feature = GetDefault<UWaterWakeFeature>();
    if (!TestNotNull(TEXT("Drop"), Feature->Drop.Get()))
        return false;
    // wake::Drop calls a size of 1 about 7 cm across.
    TestNearlyEqual(TEXT("Drop size"), Feature->Drop->GetBounds().BoxExtent.X, 3.4, .4);
    const UMaterialInterface* Paint = Feature->Drop->GetMaterial(0);
    TestTrue(TEXT("Drop paint"), Paint && Paint->GetName() == TEXT("Drop"));

    // The stream reads the wake from these two. Renamed, the water would lie dead without a word.
    const auto* Stream = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Features/PineValley/Stream.Stream"));
    if (!TestNotNull(TEXT("Stream"), Stream))
        return false;
    UTexture* Ripples = nullptr;
    TestTrue(TEXT("Stream reads Ripples"), Stream->GetTextureParameterValue(TEXT("Ripples"), Ripples) && Ripples);
    FLinearColor At;
    TestTrue(TEXT("Stream reads RippleAt"), Stream->GetVectorParameterValue(TEXT("RippleAt"), At));
    // Streams nobody paints keep their own rings.
    TestEqual(TEXT("Unpainted"), At.A, 0.f);
    return true;
}

#endif
