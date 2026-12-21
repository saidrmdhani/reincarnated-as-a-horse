#pragma once
#include "CoreMinimal.h"
#include "Foundation/PastureFeature.h"
#include "InheritedBodiesFeature.generated.h"

// Opt in together with WorldBrowser. The browser reads its existing world
// snapshot; this feature does not create or mutate populations.
UCLASS()
class HORSEGAME_API UInheritedBodiesFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;
};
