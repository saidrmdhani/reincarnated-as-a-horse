#pragma once

#include "Foundation/PastureProbe.h"
#include "JumpBufferProbe.generated.h"

UCLASS()
class UJumpBufferProbe : public UPastureProbe
{
    GENERATED_BODY()
public:
    virtual void BeginPlay() override;
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;

private:
    UFUNCTION()
    void MovementChanged(ACharacter* Character, EMovementMode Previous, uint8 PreviousCustom);

    UPROPERTY(Replicated)
    int32 ServerTakeoffs = 0;
    int32 LocalTakeoffs = 0;
    int32 Round = 0, Stage = 0;
    float StageTime = 0, GroundZ = 0;
    bool bReleased = false, bSuppressed = false;
};

UCLASS()
class UJumpBufferProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    UJumpBufferProbeFeature() { ProbeClass = UJumpBufferProbe::StaticClass(); }
};
