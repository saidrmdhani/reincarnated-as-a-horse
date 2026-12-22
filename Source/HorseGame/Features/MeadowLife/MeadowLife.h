#pragma once

#include "Components/ActorComponent.h"
#include "Features/MeadowLife/Meadow.h"
#include "Features/Weather/HorseWeathering.h"
#include "Foundation/PastureFeature.h"
#include "MeadowLife.generated.h"

class UInstancedStaticMeshComponent;
class USoundAttenuation;
class USoundBase;
class UStaticMesh;

// Songbirds, hares and butterflies on every map, each busy with its own affairs until a horse comes.
UCLASS()
class HORSEGAME_API UMeadowLifeFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    UMeadowLifeFeature();
    virtual void OnWorldBeginPlay(UWorld& World) override;

    // One per meadow::Mesh, in order.
    UPROPERTY()
    TArray<TObjectPtr<UStaticMesh>> Parts;
    UPROPERTY()
    TArray<TObjectPtr<USoundBase>> Flutters;
};

// Rendered clients only, one per world. Nothing replicates: every patch of ground owns its creatures,
// the shared clock says where they are now, and the horses everyone can see are what frightens them.
UCLASS()
class UMeadowLife : public UActorComponent
{
    GENERATED_BODY()
public:
    UMeadowLife();
    void Setup(const UMeadowLifeFeature& Feature);
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick) override;

    // How many of each are about, for reports and films.
    int32 Birds() const { return Count(0); }
    int32 Hares() const { return Count(1); }
    int32 Butterflies() const { return Count(2); }
    // The settled creatures of a kind: 0 songbird, 1 hare, 2 butterfly, 3 perched songbird.
    // Each keeps its slot for as long as its patch is lived in.
    struct FSeen
    {
        int32 Slot;
        FVector At;
    };
    TArray<FSeen> Seen(int32 Kind) const;
    FVector Where(int32 Kind, int32 Slot) const;

private:
    enum EKind : uint8 { Songbirds, Hare, Flutterers, KindCount };

    // Creatures that keep together. The patch they live on is theirs for good.
    struct FGroup
    {
        EKind Kind = Songbirds;
        uint32 Hash = 0;
        FIntPoint Cell;
        meadow::Vec Middle, Spot;  // the patch, and where on it they are now
        meadow::Rail Rail;         // what a flock there is perched on, if anything
        int64 Epoch = MIN_int64;
        bool bSpot = false;        // Spot is somewhere they can stand
        bool bAway = false;        // roosting out of sight: night or weather
        float Quiet = 0;           // seconds since something last frightened them
        TArray<int32, TInlineAllocator<8>> Members;
    };
    struct FLand;
    struct FAir;

    int32 Count(int32 Kind) const;
    UInstancedStaticMeshComponent* AddPool(UStaticMesh* Mesh, int32 Size, bool bShadow, float Far);
    void Settle(const FVector& View);
    void AddGroup(EKind Kind, FIntPoint Cell, uint32 Hash, const FVector& View);
    bool FindSpot(const FGroup& Group, int64 Epoch, meadow::Vec& Out, meadow::Rail& Rail) const;
    bool FindRail(const meadow::Vec& Ground, uint32 Hash, meadow::Rail& Rail) const;
    // Where one of the group goes there. Rail comes back off when there's no room for it on the rail.
    meadow::Vec Place(const FGroup& Group, int32 Member, const meadow::Vec& Spot, meadow::Rail& Rail) const;
    void Think(FGroup& Group, const FAir& Air, double Shared, float Dt);
    void Flush(FGroup& Group, const meadow::Horse& Horse, const meadow::Vec& From);
    void Planted(const UHorseWeathering::FPlant& Plant);
    void Paint(int32 Mesh, int32 First, int32 Num, float Shade, float Palette, float White);
    template <typename PartsType>
    void Show(const PartsType& Pose, int32 Slot);
    void Hide(EKind Kind, int32 Slot);

    UPROPERTY()
    TArray<TObjectPtr<UInstancedStaticMeshComponent>> Pools; // one per meadow::Mesh
    TArray<FTransform> Shown[meadow::MeshCount];
    bool bDirty[meadow::MeshCount] = {};

    TArray<meadow::Bird> Flock;
    TArray<meadow::Hare> Warren;
    TArray<meadow::Butterfly> Wings;
    TArray<int32> Free[KindCount];
    TArray<FGroup> Groups;
    TSet<FIntPoint> Cells;
    struct FStill
    {
        FVector At = FVector::ZeroVector;
        float For = 0;
    };
    TMap<TWeakObjectPtr<class AHorseRunner>, FStill> Resting;

    UPROPERTY()
    TArray<TObjectPtr<USoundBase>> Flutters;
    UPROPERTY()
    TObjectPtr<USoundAttenuation> Hearing;
    float White = 0;
    bool bListening = false;
    FRandomStream Random{17};
};
