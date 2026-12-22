#include "Features/MeadowLife/MeadowLife.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/GroundStir/Stir.h"
#include "Features/RideNaqeeb/RideNaqeeb.h"
#include "Features/Weather/WeatherState.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"
#include "Pasture.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
constexpr int32 BirdCount = 32, HareCount = 5, ButterflyCount = 18;
constexpr double Cell = 2400, MeadowReach = 4600, MeadowForget = 5600; // cm around the view that is lived in
// Which meshes each kind is made of, as a range of meadow::Mesh, and how many creatures there can be.
constexpr int32 FirstMesh[] = {meadow::BirdBody, meadow::HareRump, meadow::FlyBody, meadow::MeshCount};
constexpr int32 Most[] = {BirdCount, HareCount, ButterflyCount};
const FTransform MeadowHidden(FQuat::Identity, FVector(0, 0, -100000), FVector(0.001));

FVector MeadowFrom(meadow::Vec V) { return {V.x, V.y, V.z}; }
meadow::Vec MeadowTo(const FVector& V) { return {V.X, V.Y, V.Z}; }
} // namespace

struct UMeadowLife::FLand final : meadow::Land
{
    const UWorld& World;
    explicit FLand(const UWorld& InWorld) : World(InWorld) {}

    virtual bool stand(meadow::Vec Above, meadow::Vec& At, meadow::Vec& Normal) override
    {
        FHitResult Hit;
        const FCollisionQueryParams Params(SCENE_QUERY_STAT(MeadowLifeStand), true);
        const FVector Top = MeadowFrom(Above);
        if (!World.LineTraceSingleByChannel(Hit, Top, Top - FVector(0, 0, 2000), ECC_Visibility, Params) || Cast<APawn>(Hit.GetActor()) ||
            Hit.ImpactNormal.Z < .7f || Weather::SurfaceAt(&World, Hit.ImpactPoint) == Weather::ESurface::Water)
            return false;
        At = MeadowTo(Hit.ImpactPoint);
        Normal = MeadowTo(Hit.ImpactNormal);
        return true;
    }

    // Trunks, rails, rocks, water and horses all stand in a hare's way.
    virtual bool clear(meadow::Vec Start, meadow::Vec End) override
    {
        meadow::Vec Ground, Normal;
        if (!stand(End + meadow::kUp * 140, Ground, Normal))
            return false;
        FHitResult Hit;
        const FCollisionQueryParams Params(SCENE_QUERY_STAT(MeadowLifeClear), false);
        const FVector Lift(0, 0, 30);
        return !World.SweepSingleByChannel(Hit, MeadowFrom(Start) + Lift, MeadowFrom(Ground) + Lift, FQuat::Identity, ECC_Pawn,
                                           FCollisionShape::MakeSphere(13), Params) ||
               Hit.bStartPenetrating || Hit.ImpactNormal.Z > .7f;
    }

    // Bushes and low boughs only answer the camera's sweeps.
    virtual bool open(meadow::Vec At) override
    {
        FHitResult Hit;
        const FCollisionQueryParams Params(SCENE_QUERY_STAT(MeadowLifeOpen), true);
        return !World.LineTraceSingleByChannel(Hit, MeadowFrom(At) + FVector(0, 0, 220), MeadowFrom(At) + FVector(0, 0, 8), ECC_Camera, Params) ||
               Cast<APawn>(Hit.GetActor());
    }
};

struct UMeadowLife::FAir
{
    Weather::FNow Now;
    bool bWeather = false;
    TArray<meadow::Horse, TInlineAllocator<4>> Horses;
    TArray<float, TInlineAllocator<4>> Still; // seconds each has stood

    meadow::Vec Wind(const meadow::Vec& At) const { return MeadowTo(bWeather ? Weather::WindAt(Now, MeadowFrom(At)) : FVector(40, 90, 0)); }
    // With what a horse drags past.
    meadow::Vec Moving(const meadow::Vec& At) const
    {
        meadow::Vec Sum = Wind(At) * .5;
        for (const meadow::Horse& Horse : Horses)
            Sum = Sum + stir::slipstream(At, Horse.at, Horse.vel);
        return Sum;
    }
    // The horse that matters most to a creature here: the one it would have to leave for soonest.
    const meadow::Horse* Nearest(const meadow::Vec& At) const
    {
        const meadow::Horse* Best = nullptr;
        double Least = 6000;
        for (const meadow::Horse& Horse : Horses)
        {
            const double Room = meadow::flat(Horse.at - At) - meadow::reach(Horse, At, 80, 250, .5);
            if (Room < Least)
                Least = Room, Best = &Horse;
        }
        return Best;
    }
    // Small birds sit out the night and heavy weather. Butterflies want sun.
    bool Out(EKind Kind) const
    {
        if (!bWeather || Kind == Hare)
            return true;
        if (Kind == Flutterers)
            return Now.Daylight > .6f && Now.Air.Rain < .08f && Now.Air.Snow < .02f && Now.Ground.Snow < .2f && Now.WindStrength < 1.6f;
        return Now.Daylight > .3f && Now.Air.Rain < .5f && Now.Air.Snow < .6f;
    }
};

UMeadowLifeFeature::UMeadowLifeFeature()
{
    bEnabledByDefault = true;
    const TCHAR* Names[] = {TEXT("BirdBody"), TEXT("BirdHead"), TEXT("BirdWingL"), TEXT("BirdWingR"), TEXT("BirdTail"), TEXT("BirdLeg"),
                            TEXT("HareRump"), TEXT("HareChest"), TEXT("HareHead"), TEXT("HareEar"), TEXT("HareForeleg"), TEXT("HareHindleg"), TEXT("HareScut"),
                            TEXT("ButterflyBody"), TEXT("ButterflyWingL"), TEXT("ButterflyWingR")};
    static_assert(UE_ARRAY_COUNT(Names) == meadow::MeshCount);
    for (const TCHAR* Name : Names)
    {
        ConstructorHelpers::FObjectFinder<UStaticMesh> Part(*FString::Printf(TEXT("/Game/Features/MeadowLife/%sMesh.%sMesh"), Name, Name));
        Parts.Add(Part.Object);
    }
    for (const TCHAR* Name : {TEXT("Flutter1"), TEXT("Flutter2"), TEXT("Flutter3")})
    {
        ConstructorHelpers::FObjectFinder<USoundBase> Take(*FString::Printf(TEXT("/Game/Features/MeadowLife/%s.%s"), Name, Name));
        Flutters.Add(Take.Object);
    }
}

void UMeadowLifeFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_DedicatedServer || !FApp::CanEverRender() || Parts.Contains(nullptr))
        return;
    auto* Life = NewObject<UMeadowLife>(World.GetWorldSettings(), TEXT("MeadowLife"));
    Life->Setup(*this);
    Life->RegisterComponent();
}

UMeadowLife::UMeadowLife()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

int32 UMeadowLife::Count(int32 Kind) const { return Most[Kind] - Free[Kind].Num(); }

UInstancedStaticMeshComponent* UMeadowLife::AddPool(UStaticMesh* Mesh, int32 Size, bool bShadow, float Far)
{
    auto* Pool = NewObject<UInstancedStaticMeshComponent>(GetOwner());
    Pool->SetMobility(EComponentMobility::Movable);
    Pool->SetStaticMesh(Mesh);
    Pool->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Pool->SetCastShadow(bShadow);
    Pool->bAffectDistanceFieldLighting = false;
    Pool->NumCustomDataFloats = 3;
    Pool->SetCullDistances(Far * .8f, Far);
    Pool->RegisterComponent();
    TArray<FTransform> Start;
    Start.Init(MeadowHidden, Size);
    Pool->AddInstances(Start, false, true);
    Pools.Add(Pool);
    return Pool;
}

void UMeadowLife::Setup(const UMeadowLifeFeature& Feature)
{
    for (int32 Kind = 0; Kind < KindCount; ++Kind)
    {
        for (int32 Mesh = FirstMesh[Kind]; Mesh < FirstMesh[Kind + 1]; ++Mesh)
        {
            const int32 Size = Most[Kind] * meadow::uses(Mesh);
            AddPool(Feature.Parts[Mesh], Size, Kind != Flutterers && Mesh != meadow::BirdLeg, Kind == Songbirds ? 7500 : Kind == Hare ? 9000 : 3200);
            Shown[Mesh].Init(MeadowHidden, Size);
        }
        for (int32 I = Most[Kind]; I-- > 0;)
            Free[Kind].Add(I);
    }
    Flock.SetNum(BirdCount);
    Warren.SetNum(HareCount);
    Wings.SetNum(ButterflyCount);
    for (USoundBase* Sound : Feature.Flutters)
        if (Sound)
            Flutters.Add(Sound);
    Hearing = NewObject<USoundAttenuation>(this);
    Hearing->Attenuation.bAttenuate = Hearing->Attenuation.bSpatialize = true;
    Hearing->Attenuation.AttenuationShape = EAttenuationShape::Sphere;
    Hearing->Attenuation.AttenuationShapeExtents = FVector(300);
    Hearing->Attenuation.FalloffDistance = 2600;
}

void UMeadowLife::Paint(int32 Mesh, int32 First, int32 Num, float Shade, float Palette, float Winter)
{
    for (int32 I = First; I < First + Num; ++I)
    {
        Pools[Mesh]->SetCustomDataValue(I, 0, Shade, false);
        Pools[Mesh]->SetCustomDataValue(I, 1, Palette, false);
        Pools[Mesh]->SetCustomDataValue(I, 2, Winter, false);
    }
    bDirty[Mesh] = true;
}

template <typename PartsType>
void UMeadowLife::Show(const PartsType& Pose, int32 Slot)
{
    int32 Last = -1;
    for (const meadow::Part& Part : Pose)
    {
        const int32 Uses = meadow::uses(Part.mesh), I = Slot * Uses + (Part.mesh == Last ? 1 : 0);
        Last = Part.mesh;
        const lowpoly::Quat Q = Part.turn;
        Shown[Part.mesh][I] = FTransform(FQuat(Q.x, Q.y, Q.z, Q.w), MeadowFrom(Part.at), MeadowFrom(Part.scale));
        bDirty[Part.mesh] = true;
    }
}

void UMeadowLife::Hide(EKind Kind, int32 Slot)
{
    for (int32 Mesh = FirstMesh[Kind]; Mesh < FirstMesh[Kind + 1]; ++Mesh)
        for (int32 I = 0, Uses = meadow::uses(Mesh); I < Uses; ++I)
            if (Shown[Mesh][Slot * Uses + I].GetTranslation().Z > -90000)
            {
                Shown[Mesh][Slot * Uses + I] = MeadowHidden;
                bDirty[Mesh] = true;
            }
}

// Looks round for a fence, sign or anything else with a narrow level top.
bool UMeadowLife::FindRail(const meadow::Vec& Ground, uint32 Hash, meadow::Rail& Rail) const
{
    using namespace meadow;
    const UWorld* World = GetWorld();
    const FCollisionQueryParams Params(SCENE_QUERY_STAT(MeadowLifeRail), true);
    const auto Top = [&](const Vec& At, double From, double Deep, Vec& Out) {
        FHitResult Hit;
        const FVector Above(At.x, At.y, From);
        if (!World->LineTraceSingleByChannel(Hit, Above, Above - FVector(0, 0, Deep), ECC_Visibility, Params) || Hit.bStartPenetrating ||
            Cast<APawn>(Hit.GetActor()))
            return false;
        Out = MeadowTo(Hit.ImpactPoint);
        return true;
    };
    for (int32 I = 0; I < 10; ++I)
    {
        // The upper of two rails is looked for first.
        const Vec Way = toward(36 * I + 360 * part(Hash, 20));
        const FVector Start = ::MeadowFrom(Ground) + FVector(0, 0, I % 2 ? 48 : 92);
        FHitResult Hit;
        if (!World->LineTraceSingleByChannel(Hit, Start, Start + ::MeadowFrom(Way) * 900, ECC_Visibility, Params) || Hit.bStartPenetrating ||
            FMath::Abs(Hit.ImpactNormal.Z) > .8f || Cast<APawn>(Hit.GetActor()))
            continue;
        const Vec Across = unit({-Hit.ImpactNormal.X, -Hit.ImpactNormal.Y, 0}), Run{-Across.y, Across.x, 0};
        const Vec Face = MeadowTo(Hit.ImpactPoint) + Across * 4.5;
        Vec Middle, Past;
        if (!Top(Face, Face.z + 70, 76, Middle) || !Top(Face + Across * 34, Middle.z + 5, 400, Past) || Middle.z - Past.z < 30 ||
            Middle.z - Past.z > 190)
            continue;
        // As far as it runs straight, up to a metre each way.
        Vec Next;
        if (!Top(Face + Run * 8, Middle.z + 6, 12, Next))
            continue;
        const double Rise = (Next.z - Middle.z) / 8;
        Vec Ends[2] = {Middle, Middle};
        for (int32 Side = 0; Side < 2; ++Side)
            for (int32 Step = 1; Step <= 10; ++Step)
            {
                const double Along = (Side ? 10 : -10) * Step;
                Vec At;
                const Vec Want = Middle + Run * Along + kUp * (Rise * Along);
                if (!Top(Want, Want.z + 6, 12, At) || FMath::Abs(At.z - Want.z) > 1.5)
                    break;
                Ends[Side] = At;
            }
        if (length(Ends[1] - Ends[0]) < 35)
            continue;
        Rail = {Ends[0], Ends[1], true};
        return true;
    }
    return false;
}

// Somewhere on their patch to spend this stretch of the clock. Everyone's clock gives the same answer.
bool UMeadowLife::FindSpot(const FGroup& Group, int64 Epoch, meadow::Vec& Out, meadow::Rail& Rail) const
{
    FLand Land(*GetWorld());
    const uint32 Now = meadow::mix(Group.Hash + uint32(Epoch));
    // Small birds spend half their time perched, and like to feed on bare ground.
    const bool bPerch = Group.Kind == Songbirds && meadow::part(Now, 21) < .55, bBare = Group.Kind == Songbirds || meadow::part(Now, 22) < .4;
    bool bFound = false;
    for (int32 Try = 0; Try < 10; ++Try)
    {
        meadow::Vec At, Normal;
        if (!meadow::settle(Land, meadow::site(Group.Hash, Epoch, Try, Group.Middle, Cell * .47) + meadow::kUp * 900, At, Normal) || Normal.z < .82)
            continue;
        const auto Surface = Weather::SurfaceAt(GetWorld(), MeadowFrom(At));
        if (Surface != Weather::ESurface::Grass && (Surface != Weather::ESurface::Trail || Group.Kind == Flutterers))
            continue;
        if (bPerch && FindRail(At, meadow::mix(Now + Try), Rail))
        {
            Out = (Rail.a + Rail.b) * .5;
            return true;
        }
        if (!bFound || (bBare && !bPerch && Surface == Weather::ESurface::Trail))
            Out = At, bFound = true;
        if (!bPerch && (!bBare || Group.Kind == Flutterers || Surface == Weather::ESurface::Trail))
            return true;
    }
    return bFound;
}

// Each keeps its own distance from the others.
meadow::Vec UMeadowLife::Place(const FGroup& Group, int32 Member, const meadow::Vec& Spot, meadow::Rail& Rail) const
{
    using namespace meadow;
    if (Group.Kind == Hare && Member == 0)
        return Spot;
    const uint32 Hash = mix(Group.Hash + 977u * Member + uint32(Group.Epoch));
    FLand Land(*GetWorld());
    if (Rail.on)
    {
        const int32 Room = FMath::Min(Group.Members.Num(), int32(length(Rail.b - Rail.a) / 24));
        if (Member < Room)
            return perch(Land, Rail, length(Rail.b - Rail.a) * (Member + .3 + .4 * part(Hash, 2)) / Room);
        Rail = {};
    }
    const Vec Beside = Spot + toward(360 * part(Hash, 0)) * (Group.Kind == Songbirds ? 30 + 130 * part(Hash, 1) : 80 + 300 * part(Hash, 1));
    Vec At, Normal;
    if (settle(Land, Beside + kUp * 160, At, Normal) && (Group.Rail.on || std::fabs(At.z - Spot.z) < 90))
        return At;
    return Spot;
}

void UMeadowLife::AddGroup(EKind Kind, FIntPoint At, uint32 Hash, const FVector& View)
{
    using namespace meadow;
    FGroup Group;
    Group.Kind = Kind;
    Group.Hash = Hash;
    Group.Cell = At;
    Group.Middle = {(At.X + .5) * Cell, (At.Y + .5) * Cell, View.Z};
    Group.Quiet = 100;
    const int32 Size = Kind == Songbirds ? 3 + int32(part(Hash, 2) * 4) : Kind == Hare ? 1 + (part(Hash, 2) < .3) : 1 + int32(part(Hash, 2) * 3);
    // A flock is mostly one species.
    const int32 Species = int32(part(Hash, 3) * 3);
    for (int32 I = 0; I < Size && Free[Kind].Num(); ++I)
    {
        const int32 Slot = Free[Kind].Pop();
        const uint32 Own = mix(Hash + 31u * (I + 1));
        Group.Members.Add(Slot);
        if (Kind == Songbirds)
        {
            Flock[Slot] = {};
            Flock[Slot].start(Own, {}, Species);
            Flock[Slot].mood = Bird::Hidden; // until the group knows where it is
        }
        else if (Kind == Hare)
        {
            Warren[Slot] = {};
            Warren[Slot].start(Own, {});
        }
        else
        {
            Wings[Slot] = {};
            Wings[Slot].start(Own, {});
        }
        const float Palette = Kind == Songbirds ? Species : Kind == Hare ? 3 : 4 + int32(part(Own, 4) * 3);
        for (int32 Mesh = FirstMesh[Kind]; Mesh < FirstMesh[Kind + 1]; ++Mesh)
            Paint(Mesh, Slot * uses(Mesh), uses(Mesh), float(part(Own, 5)), Palette, White);
    }
    if (Group.Members.Num())
        Groups.Add(MoveTemp(Group));
}

void UMeadowLife::Settle(const FVector& View)
{
    // MeadowForget the patches left behind, once their creatures are out of sight too.
    for (int32 G = Groups.Num(); G-- > 0;)
    {
        FGroup& Group = Groups[G];
        const auto Away = [&](const meadow::Vec& At) { return FVector::Dist2D(MeadowFrom(At), View) > MeadowForget; };
        bool bGone = Away(Group.Middle);
        for (const int32 Slot : Group.Members)
            bGone &= Group.Kind == Songbirds ? Flock[Slot].mood == meadow::Bird::Hidden || Away(Flock[Slot].at)
                     : Group.Kind == Hare    ? Away(Warren[Slot].at)
                                             : true;
        if (!bGone)
            continue;
        for (const int32 Slot : Group.Members)
        {
            Hide(Group.Kind, Slot);
            Free[Group.Kind].Add(Slot);
        }
        const FIntPoint Left = Group.Cell;
        Groups.RemoveAtSwap(G);
        if (!Groups.ContainsByPredicate([&](const FGroup& Other) { return Other.Cell == Left; }))
            Cells.Remove(Left);
    }
    for (auto It = Cells.CreateIterator(); It; ++It)
        if (FVector::Dist2D(FVector((It->X + .5) * Cell, (It->Y + .5) * Cell, 0), View) > MeadowForget &&
            !Groups.ContainsByPredicate([&](const FGroup& Other) { return Other.Cell == *It; }))
            It.RemoveCurrent();

    // The nearest patch that isn't known yet, one a frame.
    const int32 Span = FMath::CeilToInt(MeadowReach / Cell);
    const FIntPoint Home(FMath::FloorToInt(View.X / Cell), FMath::FloorToInt(View.Y / Cell));
    FIntPoint Best = Home;
    double Nearest = MeadowReach;
    for (int32 Y = -Span; Y <= Span; ++Y)
        for (int32 X = -Span; X <= Span; ++X)
        {
            const FIntPoint At = Home + FIntPoint(X, Y);
            const double Far = FVector2D::Distance(FVector2D((At.X + .5) * Cell, (At.Y + .5) * Cell), FVector2D(View));
            if (Far < Nearest && !Cells.Contains(At))
                Nearest = Far, Best = At;
        }
    if (Nearest >= MeadowReach)
        return;
    Cells.Add(Best);
    const uint32 Hash = meadow::mix(uint32(Best.X) * 73856093u ^ uint32(Best.Y) * 19349663u ^ 0x5bd1e995u);
    if (meadow::part(Hash, 10) < .42)
        AddGroup(Songbirds, Best, meadow::mix(Hash + 1), View);
    if (meadow::part(Hash, 11) < .13)
        AddGroup(Hare, Best, meadow::mix(Hash + 2), View);
    if (meadow::part(Hash, 12) < .45)
        AddGroup(Flutterers, Best, meadow::mix(Hash + 3), View);
}

void UMeadowLife::Flush(FGroup& Group, const meadow::Horse& Horse, const meadow::Vec& Source)
{
    using namespace meadow;
    const bool bBirds = Group.Kind == Songbirds;
    UWorld* World = GetWorld();
    FLand Land(*World);
    Group.Quiet = 0;
    Vec Goal = Group.Spot, Crown;
    double Best = -1e9;
    bool bCrown = false;
    for (int32 I = 0; I < 7; ++I)
    {
        const uint32 Hash = mix(Group.Hash + 131u * I + uint32(Group.Epoch));
        const Vec Way = toward(360 * (I + .7 * part(Hash, 0)) / 7);
        const Vec Try = Source + Way * lerp(bBirds ? 1800 : 2600, bBirds ? 3400 : 4400, part(Hash, 1));
        Vec At, Normal;
        if (!Land.stand(Try + kUp * 700, At, Normal) || Normal.z < .8)
            continue;
        const auto Surface = Weather::SurfaceAt(World, MeadowFrom(At));
        if (Surface != Weather::ESurface::Grass && Surface != Weather::ESurface::Trail)
            continue;
        double Score = refuge(Source, At, Horse) + .3 * part(Hash, 2);
        FHitResult Hit;
        const FCollisionQueryParams Params(SCENE_QUERY_STAT(MeadowLifeCrown), true);
        const bool bTree = World->LineTraceSingleByChannel(Hit, MeadowFrom(At) + FVector(0, 0, 160), MeadowFrom(At) + FVector(0, 0, 1700), ECC_Camera, Params) &&
                           Hit.Distance > 40 && !Cast<APawn>(Hit.GetActor());
        // Small birds make for a tree when there is one. A hare wants open ground.
        Score += bTree ? (bBirds ? .5 : -.4) : 0;
        if (Score > Best)
        {
            Best = Score, Goal = At, bCrown = bTree && bBirds;
            if (bTree)
                Crown = MeadowTo(Hit.ImpactPoint) + kUp * 90;
        }
    }
    if (Best < -1e8)
        return;
    Group.Spot = Goal;
    Group.Rail = {};
    if (!bBirds)
    {
        for (int32 I = 0; I < Group.Members.Num(); ++I)
        {
            meadow::Rail None;
            Warren[Group.Members[I]].bolt(Place(Group, I, Goal, None));
        }
        return;
    }
    // Fright runs through a flock from the bird that saw it first.
    int32 Left = 0;
    for (int32 I = 0; I < Group.Members.Num(); ++I)
    {
        Bird& One = Flock[Group.Members[I]];
        if (!One.grounded())
            continue;
        ++Left;
        const double Far = flat(One.at - Source);
        meadow::Rail None;
        One.leave(bCrown ? Crown + toward(50. * I) * 40 : Place(Group, I, Goal, None), bCrown, Far < 1 ? 0 : .04 + Far / 1100 + .12 * One.dice.roll());
    }
    if (Left && Flutters.Num())
        UGameplayStatics::PlaySoundAtLocation(World, Flutters[Random.RandHelper(Flutters.Num())], MeadowFrom(Source) + FVector(0, 0, 40),
                                              FMath::Clamp(.35f + .1f * Left, 0.f, .85f), Random.FRandRange(.93f, 1.08f), 0, Hearing);
    // Naqeeb hears them go.
    if (Left)
        for (TActorIterator<AHorseRunner> It(World); It; ++It)
            if (auto* Mesh = It->FindComponentByClass<UNaqeebMesh>())
                Mesh->Notice(MeadowFrom(Source) + FVector(0, 0, 120), 1 - FMath::Clamp(FVector::Dist(It->GetActorLocation(), MeadowFrom(Source)) / 1800, 0., 1.));
}

void UMeadowLife::Planted(const UHorseWeathering::FPlant& Plant)
{
    if (!Plant.bHeavy)
        return;
    // Half a tonne coming down is felt a long way off.
    const meadow::Horse Horse{MeadowTo(Plant.Hoof), Plant.Horse.IsValid() ? MeadowTo(Plant.Horse->GetVelocity()) : meadow::Vec{}};
    for (FGroup& Group : Groups)
        if (Group.Kind == Songbirds && Group.bSpot)
            for (const int32 Slot : Group.Members)
                if (Flock[Slot].grounded() && Flock[Slot].fright < 0 && meadow::flat(Flock[Slot].at - Horse.at) < 900 * Flock[Slot].nerve)
                {
                    Flush(Group, Horse, Flock[Slot].at);
                    break;
                }
}

void UMeadowLife::Think(FGroup& Group, const FAir& Air, double Shared, float Dt)
{
    using namespace meadow;
    UWorld* World = GetWorld();
    FLand Land(*World);
    Group.Quiet += Dt;
    const bool bFirst = Group.Epoch == MIN_int64;
    const double Span = Group.Kind == Songbirds ? 45 + 35 * part(Group.Hash, 41) : Group.Kind == Hare ? 150 : 100;
    const int64 Epoch = epoch(Shared, Group.Hash, Span);
    const bool bAway = !Air.Out(Group.Kind);
    if (Epoch != Group.Epoch || bAway != Group.bAway)
    {
        Group.Epoch = Epoch;
        Vec Spot;
        Rail Onto;
        bool bFound = FindSpot(Group, Epoch, Spot, Onto);
        // They don't come down beside a horse on the move.
        const Horse* Close = bFound ? Air.Nearest(Spot) : nullptr;
        if (Close && flat(Close->at - Spot) < 2 * reach(*Close, Spot, 80, 250, .5))
            bFound = !bFirst && Group.bSpot, Spot = Group.Spot, Onto = Group.Rail;
        // One that has stood quietly for a while is only part of the field, and it stirs up things to eat.
        if (Group.Kind == Songbirds && !bFirst)
            for (int32 I = 0; I < Air.Horses.Num(); ++I)
                if (Air.Still[I] > 9 && flat(Air.Horses[I].at - Group.Middle) < 3200 && part(Group.Hash + uint32(Epoch), 6) < .75)
                {
                    Vec At, Normal;
                    if (settle(Land, Air.Horses[I].at + toward(360 * part(Group.Hash + uint32(Epoch), 7)) * 300 + kUp * 120, At, Normal))
                        Spot = At, Onto = {}, bFound = true;
                }
        Group.bAway = bAway;
        if (bFound && !bAway)
        {
            Group.Spot = Spot;
            Group.Rail = Onto;
            Group.bSpot = true;
            for (int32 I = 0; I < Group.Members.Num(); ++I)
            {
                const int32 Slot = Group.Members[I];
                Rail Perch = Onto;
                const Vec Own = Place(Group, I, Spot, Perch);
                if (Group.Kind == Songbirds)
                {
                    Bird& One = Flock[Slot];
                    if (bFirst)
                        One.at = One.goal = One.under = Own, One.rail = Perch, One.mood = Bird::Feed;
                    else
                    {
                        if (One.mood == Bird::Hidden && flat(One.at) < 1) // it has yet to be seen anywhere
                            One.at = Own + toward(360 * part(Group.Hash, 8)) * 2600 + kUp * 900;
                        One.leave(Own, false, .1 + 1.7 * One.dice.roll(), Perch);
                    }
                }
                else if (Group.Kind == Hare && bFirst)
                    Warren[Slot].at = Warren[Slot].goal = Own;
                else if (Group.Kind == Flutterers && bFirst)
                    Wings[Slot].at = Wings[Slot].goal = Own;
            }
        }
        else if (Group.Kind == Songbirds && bAway && !bFirst)
            // Off to roost, out of sight.
            for (const int32 Slot : Group.Members)
                if (Flock[Slot].mood != Bird::Hidden)
                    Flock[Slot].leave(Flock[Slot].at + toward(360 * part(Group.Hash, 9)) * 3600 + kUp * 1100, true, 1.5 * Flock[Slot].dice.roll());
    }
    if (!Group.bSpot)
        return;

    for (int32 I = 0; I < Group.Members.Num(); ++I)
    {
        const int32 Slot = Group.Members[I];
        if (Group.Kind == Songbirds)
        {
            Bird& One = Flock[Slot];
            if (One.mood == Bird::Hidden)
            {
                Hide(Songbirds, Slot);
                continue;
            }
            const Horse* Near = Air.Nearest(One.at);
            if (Near && One.grounded() && One.fright < 0 && One.mood != Bird::Crouch &&
                flat(Near->at - One.at) < reach(*Near, One.at, 80, 250, .5) * One.nerve)
                Flush(Group, *Near, One.at);
            One.step(Dt, Land, Near, Air.Wind(One.at), Group.Spot);
            Show(One.pose(), Slot);
        }
        else if (Group.Kind == Hare)
        {
            meadow::Hare& One = Warren[Slot];
            const Horse* Near = Air.Nearest(One.at);
            const bool bPressed = Near && flat(Near->at - One.at) < reach(*Near, One.at, 220, 520, .75) * One.nerve && flat(Near->vel) > 25;
            // Pressed again on the way, it only turns off when the horse is all but on it.
            if (bPressed && (One.mood != Hare::Bolt || (Group.Quiet > 1.2f && refuge(One.at, One.goal, *Near) < -.2)))
                Flush(Group, *Near, One.at);
            One.step(Dt, Land, Near, Group.Spot);
            Show(One.pose(), Slot);
        }
        else
        {
            Butterfly& One = Wings[Slot];
            const uint32 Own = mix(Group.Hash + 977u * I);
            const Vec Gust = Air.Moving(One.at);
            const Horse* Near = Air.Nearest(One.at);
            const bool bHere = !Group.bAway;
            if (!bHere && One.resting)
            {
                Hide(Flutterers, Slot); // folded under a leaf
                continue;
            }
            // On to the next flower by its own clock, or sooner if something looms over it.
            const bool bLooms = One.resting && Near && flat(Near->at - One.at) < 90 + .35 * flat(Near->vel);
            One.wait -= Dt;
            if (One.resting && (One.wait <= 0 || bLooms))
            {
                const Vec Aim = site(Own, epoch(Shared, Own, 7), bLooms, Group.Spot, 420);
                Vec Ground, Normal;
                One.wait = 5 + 8 * One.dice.roll();
                if (flat(Aim - One.at) > 60 && Land.stand(Aim + kUp * 260, Ground, Normal))
                {
                    // Flower heads only answer the camera's sweeps.
                    FHitResult Hit;
                    const FCollisionQueryParams Params(SCENE_QUERY_STAT(MeadowLifeFlower), true);
                    One.normal = Normal;
                    if (World->LineTraceSingleByChannel(Hit, MeadowFrom(Ground) + FVector(0, 0, 90), MeadowFrom(Ground), ECC_Camera, Params) &&
                        !Cast<APawn>(Hit.GetActor()))
                        Ground = MeadowTo(Hit.ImpactPoint), One.normal = unit(MeadowTo(Hit.ImpactNormal) + kUp);
                    One.fly(Ground);
                }
            }
            One.step(Dt, Gust);
            Show(One.pose(), Slot);
        }
    }
}

TArray<UMeadowLife::FSeen> UMeadowLife::Seen(int32 Kind) const
{
    const bool bPerched = Kind == KindCount;
    if (bPerched)
        Kind = Songbirds;
    TArray<FSeen> All;
    for (const FGroup& Group : Groups)
        if (Group.Kind == Kind && Group.bSpot)
            for (const int32 Slot : Group.Members)
                if (Kind != Songbirds || (Flock[Slot].grounded() && Flock[Slot].rail.on == bPerched))
                    All.Add({Slot, Where(Kind, Slot)});
    return All;
}

FVector UMeadowLife::Where(int32 Kind, int32 Slot) const
{
    return MeadowFrom(Kind == Hare ? Warren[Slot].at : Kind == Flutterers ? Wings[Slot].at : Flock[Slot].at);
}

void UMeadowLife::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(DeltaTime, TickType, Tick);
    UWorld* World = GetWorld();
    const APlayerController* Player = World->GetFirstPlayerController();
    if (!Player || !Player->GetPawn() || Pools.Num() < meadow::MeshCount)
        return;
    if (!bListening)
        if (auto* Weathering = UHorseWeathering::Find(World))
        {
            bListening = true;
            Weathering->Planted.AddUObject(this, &UMeadowLife::Planted);
        }
    FVector View;
    FRotator Unused;
    Player->GetPlayerViewPoint(View, Unused);

    const float Dt = FMath::Min(DeltaTime, .1f);
    FAir Air;
    Air.bWeather = Weather::Now(World, Air.Now);
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
    {
        const FVector At = It->GetActorLocation(), Velocity = It->GetVelocity();
        FStill& Still = Resting.FindOrAdd(*It);
        const bool bStill = Velocity.Size2D() < 12 && FVector::Dist2D(At, Still.At) < 40;
        Still.For = bStill ? Still.For + Dt : 0;
        if (!bStill)
            Still.At = At;
        Air.Horses.Add({MeadowTo(At), MeadowTo(Velocity)});
        Air.Still.Add(Still.For);
    }
    for (auto It = Resting.CreateIterator(); It; ++It)
        if (!It.Key().IsValid())
            It.RemoveCurrent();

    // A hare's coat turns with the season it finds itself in.
    const float Winter = Air.bWeather ? FMath::SmoothStep(.3f, .8f, Air.Now.Ground.Snow) : 0;
    if (FMath::Abs(Winter - White) > .02f)
    {
        White = Winter;
        for (int32 Mesh = meadow::HareRump; Mesh <= meadow::HareScut; ++Mesh)
        {
            for (int32 I = 0; I < Shown[Mesh].Num(); ++I)
                Pools[Mesh]->SetCustomDataValue(I, 2, White, false);
            bDirty[Mesh] = true;
        }
    }

    Settle(View);
    const AGameStateBase* Game = World->GetGameState();
    const double Shared = Game ? Game->GetServerWorldTimeSeconds() : World->GetTimeSeconds();
    for (FGroup& Group : Groups)
        Think(Group, Air, Shared, Dt);

    for (int32 Mesh = 0; Mesh < meadow::MeshCount; ++Mesh)
        if (bDirty[Mesh])
        {
            Pools[Mesh]->BatchUpdateInstancesTransforms(0, Shown[Mesh], true, true, true);
            bDirty[Mesh] = false;
        }
}
