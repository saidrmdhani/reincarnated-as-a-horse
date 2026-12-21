#include "Features/PineCorridor/PineCorridorFeature.h"

#include "Engine/World.h"
#include "TimerManager.h"
#include "Features/BiomeRecipes/BiomeRecipesActor.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/StreamFord/StreamFordActor.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

void UPineCorridorFeature::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    // The stream must carve the field before the biome plans on it.
    FString List;
    FParse::Value(FCommandLine::Get(), TEXT("PastureFeatures="), List, false);
    if (!IsListed(List, TEXT("GlobeEntry")))
        Collection.InitializeDependency<UStreamFordFeature>();
    const corridor::Design Design;
    BiomeRecipesArt::RegisterPreset(PineCorridorArt::FirsIndex, corridor::firs(Design));
    BiomeRecipesArt::RegisterPreset(PineCorridorArt::MixedIndex, corridor::mixed(Design));
}

void UPineCorridorFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_Client)
        return;
    FString List;
    FParse::Value(FCommandLine::Get(), TEXT("PastureFeatures="), List, false);
    if (IsListed(List, TEXT("GlobeEntry")))
        return; // GlobeEntry owns the regional ground and streamed tile dressing.
    // StreamBanks waits for the same stream and owns the combined spawn.
    if (IsListed(List, TEXT("StreamBanks")))
        return;
    if (IsListed(List, TEXT("BiomeRecipes")) || IsListed(List, TEXT("PlanetGround")))
        UE_LOG(LogTemp, Warning, TEXT("PineCorridor runs its own biome on the test field: drop BiomeRecipes and PlanetGround"));
    // Plan from the stream StreamFord actually carved, once it is in the field.
    World.GetTimerManager().SetTimer(WaitForStream, FTimerDelegate::CreateUObject(this, &UPineCorridorFeature::TrySpawn), 0.25f, true);
}

void UPineCorridorFeature::Deinitialize()
{
    if (UWorld* World = GetWorld())
        World->GetTimerManager().ClearTimer(WaitForStream);
    Super::Deinitialize();
}

void UPineCorridorFeature::TrySpawn()
{
    UWorld* World = GetWorld();
    const UStreamFordFeature* Stream = World ? World->GetSubsystem<UStreamFordFeature>() : nullptr;
    const AGenerationField* Field = World ? AGenerationField::Find(World) : nullptr;
    if (!Stream || !Stream->IsReady() || !Stream->GetStream() || !Field || !Field->IsBuilt())
        return; // Keep waiting; StreamFord logs its own refusal if it cannot carve.
    World->GetTimerManager().ClearTimer(WaitForStream);
    if (const auto Error = corridor::validate(Field->Definition().layout, {}); !Error.empty())
    {
        UE_LOG(LogTemp, Error, TEXT("PineCorridor refused: %s"), UTF8_TO_TCHAR(Error.c_str()));
        return;
    }
    PineCorridorArt::Spawn(*World, corridor::recipe(*Stream->GetStream()));
}

void PineCorridorArt::Spawn(UWorld& World, const biome::Recipe& Recipe)
{
    FActorSpawnParameters Params;
    Params.bDeferConstruction = true;
    auto* Biome = World.SpawnActor<ABiomeRecipes>(ABiomeRecipes::StaticClass(), FTransform::Identity, Params);
    if (!Biome)
        return;
    BiomeRecipesArt::FDefinition Definition;
    Definition.From = PineCorridorArt::FirsIndex;
    Definition.To = PineCorridorArt::MixedIndex;
    Definition.BlendFrom = float(Recipe.blendFrom);
    Definition.BlendTo = float(Recipe.blendTo);
    Definition.bVista = false; // The test field's sightline is not part of the corridor.
    Biome->Configure(Definition);
    Biome->ConfigureOverrides(Recipe.overrides);
    Biome->FinishSpawning(FTransform::Identity);
    UE_LOG(LogTemp, Display, TEXT("PineCorridor: planted with %d clearances"), int32(Recipe.overrides.size()));
}
