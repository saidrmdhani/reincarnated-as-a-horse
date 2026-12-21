#include "Features/InheritedBodies/InheritedBodiesFeature.h"
#include "Features/InheritedBodies/InheritedBodiesLayer.h"
#include "Features/WorldBrowser/WorldBrowserActor.h"
#include "Engine/World.h"

void UInheritedBodiesFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (auto* Browser = World.GetSubsystem<UWorldBrowserFeature>())
        {
        Browser->RegisterLayer(inheritedbodies::fieldGuideLayer());
        Browser->RegisterLayer(inheritedbodies::traitLayer());
    }
}
