#pragma once

#include "Components/ActorComponent.h"
#include "Features/GroundStir/Stir.h"
#include "Features/Weather/HorseWeathering.h"
#include "Foundation/PastureFeature.h"
#include "GroundStir.generated.h"

class UInstancedStaticMeshComponent;
class UStaticMesh;

// Loose ground on every map: stones on the trail, cones, sticks and leaves under the trees, turf and
// soil torn out by hooves, dust that hangs in the wind and furrows where a horse slid.
UCLASS()
class HORSEGAME_API UGroundStirFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    UGroundStirFeature();
    virtual void OnWorldBeginPlay(UWorld& World) override;

    // One per stir::Kind, in order.
    UPROPERTY()
    TArray<TObjectPtr<UStaticMesh>> Pieces;
    UPROPERTY()
    TObjectPtr<UStaticMesh> Billow;
    UPROPERTY()
    TObjectPtr<UStaticMesh> Furrow;
};

// Rendered clients only, one per world. Nothing replicates: every client kicks the same things with
// the same hooves. Pieces live in fixed pools around the view and sleep until something reaches them.
UCLASS()
class UGroundStir : public UActorComponent
{
    GENERATED_BODY()
public:
    UGroundStir();
    void Setup(const UGroundStirFeature& Feature);
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick) override;

    // Things awake now and dust in the air, for reports.
    int32 Awake() const { return Active; }
    int32 Hanging() const { return Dust; }

private:
    struct FThing
    {
        stir::Piece Piece;
        stir::Ground Ground;
        FVector Checked = FVector(1e9); // where the ground was last looked up
        int32 Slot = INDEX_NONE;
        uint32 Hash = 0;
        FVector Crown = FVector::ZeroVector; // where a tree drops it from
        int64 Falls = 0;
        float Age = 0, Life = 0; // clods crumble
        float Shrink = 1;
    };
    struct FCell
    {
        TArray<FThing, TInlineAllocator<stir::kSeeds>> Things;
    };
    struct FHorse
    {
        FVector Hooves[4];
        FVector Last = FVector::ZeroVector;
        bool bPlanted[4] = {};
        bool bKnown = false;
        stir::Skid Skids[4];
        int32 Furrows[4] = {-1, -1, -1, -1};
    };
    struct FAir; // the weather and the horses around, this frame

    UInstancedStaticMeshComponent* AddPool(UStaticMesh* Mesh, int32 Size, int32 Floats, float Far);
    void Scatter(const FVector& View);
    void FillCell(FIntPoint At, FCell& Cell, double Z);
    void Ride(class AHorseRunner& Horse, const FAir& Air, float Dt);
    void Planted(const UHorseWeathering::FPlant& Plant);
    void Move(FThing& Thing, const FAir& Air, float Dt);
    void Show(const FThing& Thing);
    void Blow(const FAir& Air, float Dt);

    // Turf 0 is bare soil, 1 grass, 2 snow.
    void Throw(const FVector& At, const FVector& Velocity, float Size, float Turf);
    void Puff(const FVector& At, const FVector& Velocity, float Size, float Thick, bool bSnow);
    void Plough(FHorse& Horse, int32 Leg, uint8 Surface);
    bool Floor(const FVector& At, double Up, double Down, stir::Ground& Out) const;

    UPROPERTY()
    TArray<TObjectPtr<UInstancedStaticMeshComponent>> Pools; // one per kind, then dust, then furrows
    TArray<FTransform> Shown[int32(stir::Kind::Count) + 1];
    TArray<int32> Free[int32(stir::Kind::Count)];
    bool bDirty[int32(stir::Kind::Count) + 1] = {};

    TMap<FIntPoint, FCell> Cells;
    TArray<FThing> Clods;
    int32 NextClod = 0;
    TArray<stir::Billow> Billows;
    int32 NextBillow = 0, NextFurrow = 0;
    TMap<TWeakObjectPtr<AHorseRunner>, FHorse> Horses;

    int32 Active = 0, Dust = 0;
    float Wet = 0, Snow = 0;
    bool bListening = false;
    FRandomStream Random{41};
};
