#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Features/HorseMeters/Meters.h"
#include "Foundation/PastureFeature.h"
#include "HorseMeters.generated.h"

class SHorseMetersHud;
class UGameViewportClient;

// Health and Happiness for one horse. Display-only for now: nothing in the game reads them, and
// riding, jumping, eating and time leave them alone. The server owns both values and sends them
// only to the horse's own player; other peers keep them unknown.
UCLASS()
class HORSEGAME_API UHorseMeters : public UActorComponent
{
    GENERATED_BODY()
public:
    UHorseMeters();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    static UHorseMeters* Find(const AActor* Horse);

    int32 GetHealth() const { return Health; }
    int32 GetHappiness() const { return Happiness; }
    int32 Get(horsemeters::Meter Which) const;

    // True once this peer holds both values: on the server after StartLevels, and on the owning
    // client after the first update. Always false for another player's horse on a client.
    bool IsKnown() const;

    // Server only. Sets both meters to their starting levels.
    void StartLevels();

    // Server only (or without an owner, for tests). Clamps to 0-100 and changes one meter.
    // Returns false on a client.
    bool SetLevel(horsemeters::Meter Which, int32 Value);

private:
    bool CanWrite() const;

    UPROPERTY(Replicated)
    int32 Health = horsemeters::kUnknown;

    UPROPERTY(Replicated)
    int32 Happiness = horsemeters::kUnknown;
};

// On by default: every horse gets meters, and the local player sees their own in the corner.
UCLASS()
class HORSEGAME_API UHorseMetersFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    UHorseMetersFeature();
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void Deinitialize() override;
    virtual void HorseReady(AHorseRunner& Horse) override;

private:
    void AttachHud();

    TSharedPtr<SHorseMetersHud> Hud;
    TWeakObjectPtr<UGameViewportClient> HudViewport;
    FTimerHandle AttachTimer;
};
