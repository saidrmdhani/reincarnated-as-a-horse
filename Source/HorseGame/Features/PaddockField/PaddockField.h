#pragma once

#include "CoreMinimal.h"
#include "Foundation/PastureFeature.h"
#include "PaddockField.generated.h"

// The server owns the layout and safe returns. No planet, staging or wardrobe state is involved.
UCLASS()
class HORSEGAME_API UPaddockFieldFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void HorseReady(AHorseRunner& Horse) override;
    virtual void Deinitialize() override;

    // Authority only. The caller releases holds before a personal or group rescue.
    static bool Rescue(AHorseRunner& Horse);
    static double GroundZ(const UWorld& World, double X, double Y);

private:
    void GuardBounds();
    FTimerHandle BoundsTimer;
    bool bArenaHidden = false;
};
