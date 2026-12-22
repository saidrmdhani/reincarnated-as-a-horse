#include "Features/GroundStir/GroundStir.h"
#include "Components/CapsuleComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/RideNaqeeb/RideNaqeeb.h"
#include "Features/Weather/WeatherState.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/App.h"
#include "Pasture.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
using stir::Kind;
constexpr int32 KindCount = int32(Kind::Count), DustPool = KindCount, FurrowPool = KindCount + 1;
constexpr int32 PoolSize[] = {96, 180, 110, 70, 110};
constexpr int32 BillowCount = 56, FurrowCount = 48;
constexpr double Reach = 2600, Forget = 3300; // cm around the view that is scattered and kept
constexpr int32 CellsPerFrame = 2;
constexpr float PrintLength = 13;  // cm, the Hoofprint mesh at full scale
constexpr float FurrowLife = 45;
const FTransform StirHidden(FQuat::Identity, FVector(0, 0, -100000), FVector(0.001));

FVector From(stir::Vec V) { return {V.x, V.y, V.z}; }
stir::Vec To(const FVector& V) { return {V.X, V.Y, V.Z}; }
} // namespace

struct UGroundStir::FAir
{
    Weather::FNow Now;
    bool bWeather = false;
    TArray<TPair<FVector, FVector>, TInlineAllocator<4>> Horses; // middle, velocity

    // Air at a place, slower close to the ground.
    stir::Vec At(const stir::Vec& Place, double Low) const
    {
        const FVector Wind = bWeather ? Weather::WindAt(Now, From(Place)) : FVector(40, 90, 0);
        stir::Vec Sum = To(Wind) * Low;
        for (const auto& Horse : Horses)
            Sum = Sum + stir::slipstream(Place, To(Horse.Key), To(Horse.Value));
        return Sum;
    }
};

UGroundStirFeature::UGroundStirFeature()
{
    bEnabledByDefault = true;
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Clod(TEXT("/Game/Features/GroundStir/ClodMesh.ClodMesh"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Pebble(TEXT("/Game/Features/GroundStir/PebbleMesh.PebbleMesh"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cone(TEXT("/Game/Features/GroundStir/ConeMesh.ConeMesh"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Stick(TEXT("/Game/Features/GroundStir/StickMesh.StickMesh"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Leaf(TEXT("/Game/Features/GroundStir/LeafMesh.LeafMesh"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Dust(TEXT("/Game/Features/GroundStir/BillowMesh.BillowMesh"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Print(TEXT("/Game/Features/Weather/Hoofprint.Hoofprint"));
    Pieces = {Clod.Object, Pebble.Object, Cone.Object, Stick.Object, Leaf.Object};
    Billow = Dust.Object;
    Furrow = Print.Object;
}

void UGroundStirFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_DedicatedServer || !FApp::CanEverRender() || !Billow || !Furrow || Pieces.Contains(nullptr))
        return;
    auto* Stir = NewObject<UGroundStir>(World.GetWorldSettings(), TEXT("GroundStir"));
    Stir->Setup(*this);
    Stir->RegisterComponent();
}

UGroundStir::UGroundStir()
{
    PrimaryComponentTick.bCanEverTick = true;
    // After the horses have posed, so a hoof strikes where it is drawn.
    PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

UInstancedStaticMeshComponent* UGroundStir::AddPool(UStaticMesh* Mesh, int32 Size, int32 Floats, float Far)
{
    auto* Pool = NewObject<UInstancedStaticMeshComponent>(GetOwner());
    Pool->SetMobility(EComponentMobility::Movable);
    Pool->SetStaticMesh(Mesh);
    Pool->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Pool->SetCastShadow(false);
    Pool->bAffectDistanceFieldLighting = false;
    Pool->NumCustomDataFloats = Floats;
    Pool->SetCullDistances(Far * .75f, Far);
    Pool->RegisterComponent();
    TArray<FTransform> Start;
    Start.Init(StirHidden, Size);
    Pool->AddInstances(Start, false, true);
    Pools.Add(Pool);
    return Pool;
}

void UGroundStir::Setup(const UGroundStirFeature& Feature)
{
    for (int32 K = 0; K < KindCount; ++K)
    {
        AddPool(Feature.Pieces[K], PoolSize[K], 2, 3200);
        Shown[K].Init(StirHidden, PoolSize[K]);
        if (K != int32(Kind::Clod))
            for (int32 I = PoolSize[K]; I-- > 0;)
                Free[K].Add(I);
    }
    AddPool(Feature.Billow, BillowCount, 2, 9000);
    Shown[DustPool].Init(StirHidden, BillowCount);
    AddPool(Feature.Furrow, FurrowCount, 3, 4500);
    Clods.SetNum(PoolSize[int32(Kind::Clod)]);
    for (int32 I = 0; I < Clods.Num(); ++I)
        Clods[I].Slot = I;
    Billows.SetNum(BillowCount);
}

bool UGroundStir::Floor(const FVector& At, double Up, double Down, stir::Ground& Out) const
{
    FHitResult Hit;
    const FCollisionQueryParams Params(SCENE_QUERY_STAT(GroundStir), true);
    if (!GetWorld()->LineTraceSingleByChannel(Hit, At + FVector(0, 0, Up), At - FVector(0, 0, Down), ECC_Visibility, Params))
        return false;
    if (Cast<APawn>(Hit.GetActor()))
        return false;
    Out = {To(Hit.ImpactPoint), To(Hit.ImpactNormal)};
    return true;
}

void UGroundStir::FillCell(FIntPoint At, FCell& Cell, double Z)
{
    for (int32 I = 0; I < stir::kSeeds; ++I)
    {
        const stir::Seed Seed = stir::seed(At.X, At.Y, I);
        FThing Thing;
        if (!Floor(FVector(Seed.x, Seed.y, Z), 900, 1500, Thing.Ground) || Thing.Ground.normal.z < .72)
            continue;
        const FVector Spot = From(Thing.Ground.at);
        const Weather::ESurface Surface = Weather::SurfaceAt(GetWorld(), Spot);
        if (Surface != Weather::ESurface::Grass && Surface != Weather::ESurface::Trail)
            continue;
        // Crowns only answer the camera's sweeps, so one overhead means a tree.
        FHitResult Crown;
        const FCollisionQueryParams Params(SCENE_QUERY_STAT(GroundStirCrown), true);
        const bool bCrown = GetWorld()->LineTraceSingleByChannel(Crown, Spot + FVector(0, 0, 160), Spot + FVector(0, 0, 1700), ECC_Camera, Params) &&
                            Crown.Distance > 40 && !Cast<APawn>(Crown.GetActor());
        Kind What;
        if (!stir::litter(Seed.pick, Surface == Weather::ESurface::Trail, bCrown, What) || !Free[int32(What)].Num())
            continue;
        Thing.Piece.kind = What;
        Thing.Piece.size = Seed.size;
        const stir::Vec Up = Thing.Ground.normal;
        Thing.Piece.turn = stir::lie(lowpoly::between({0, 0, 1}, Up) * lowpoly::about({0, 0, 1}, Seed.yaw), Up);
        if (What != Kind::Leaf) // any side up
            Thing.Piece.turn = Thing.Piece.turn * lowpoly::about({1, 0, 0}, stir::part(Seed.hash, 5) * 360);
        Thing.Piece.at = Thing.Ground.at + Up * (stir::support(Thing.Piece, Up) * .8); // a little sunk in
        Thing.Checked = Spot;
        Thing.Hash = Seed.hash;
        Thing.Slot = Free[int32(What)].Pop();
        if (bCrown && (What == Kind::Cone || What == Kind::Leaf))
            Thing.Crown = Crown.ImpactPoint;
        Pools[int32(What)]->SetCustomDataValue(Thing.Slot, 0, float(stir::part(Seed.hash, 6)), false);
        Pools[int32(What)]->SetCustomDataValue(Thing.Slot, 1, 1, false);
        Show(Thing);
        Cell.Things.Add(Thing);
    }
}

void UGroundStir::Scatter(const FVector& View)
{
    for (auto It = Cells.CreateIterator(); It; ++It)
    {
        const FVector2D Middle((It.Key().X + .5) * stir::kCell, (It.Key().Y + .5) * stir::kCell);
        if (FVector2D::Distance(Middle, FVector2D(View)) < Forget)
            continue;
        for (FThing& Thing : It.Value().Things)
        {
            const int32 K = int32(Thing.Piece.kind);
            Shown[K][Thing.Slot] = StirHidden;
            bDirty[K] = true;
            Free[K].Add(Thing.Slot);
        }
        It.RemoveCurrent();
    }
    // The nearest empty cells first, a few each frame.
    const int32 Span = FMath::CeilToInt(Reach / stir::kCell);
    const FIntPoint Home(FMath::FloorToInt(View.X / stir::kCell), FMath::FloorToInt(View.Y / stir::kCell));
    for (int32 Filled = 0; Filled < CellsPerFrame; ++Filled)
    {
        FIntPoint Best = Home;
        double Nearest = Reach;
        for (int32 Y = -Span; Y <= Span; ++Y)
            for (int32 X = -Span; X <= Span; ++X)
            {
                const FIntPoint At = Home + FIntPoint(X, Y);
                const FVector2D Middle((At.X + .5) * stir::kCell, (At.Y + .5) * stir::kCell);
                const double Far = FVector2D::Distance(Middle, FVector2D(View));
                if (Far < Nearest && !Cells.Contains(At))
                    Nearest = Far, Best = At;
            }
        if (Nearest >= Reach)
            return;
        FillCell(Best, Cells.Add(Best), View.Z);
    }
}

void UGroundStir::Show(const FThing& Thing)
{
    const int32 K = int32(Thing.Piece.kind);
    const lowpoly::Quat Q = Thing.Piece.turn;
    Shown[K][Thing.Slot] = Thing.Shrink <= .01f
                               ? StirHidden
                               : FTransform(FQuat(Q.x, Q.y, Q.z, Q.w), From(Thing.Piece.at), FVector(Thing.Piece.size * Thing.Shrink));
    bDirty[K] = true;
}

void UGroundStir::Move(FThing& Thing, const FAir& Air, float Dt)
{
    stir::Piece& Piece = Thing.Piece;
    const FVector Next = From(Piece.at + Piece.vel * Dt);
    // Look for ground again once it has moved on, or when it is about to come down.
    const double Above = Piece.at.z - Thing.Ground.at.z;
    if (FVector::DistSquared2D(Next, Thing.Checked) > FMath::Square(Above > 60 ? 80. : 14.))
    {
        stir::Ground Found;
        if (Floor(Next, 60, 1200, Found))
            Thing.Ground = Found;
        Thing.Checked = Next;
        if (Thing.Ground.at.z > Next.Z - 40 && Weather::SurfaceAt(GetWorld(), From(Thing.Ground.at)) == Weather::ESurface::Water)
        {
            // It sinks.
            Piece.asleep = true;
            Thing.Shrink = 0;
            Show(Thing);
            return;
        }
    }
    stir::step(Piece, Thing.Ground, Piece.kind == Kind::Leaf ? Air.At(Piece.at, Piece.touching ? .35 : .8) : stir::Vec{}, Dt);
    Show(Thing);
}

void UGroundStir::Throw(const FVector& At, const FVector& Velocity, float Size, float Turf)
{
    FThing& Thing = Clods[NextClod];
    NextClod = (NextClod + 1) % Clods.Num();
    Thing.Piece = {};
    Thing.Piece.kind = Kind::Clod;
    Thing.Piece.at = To(At + FVector(0, 0, 4));
    Thing.Piece.vel = To(Velocity);
    Thing.Piece.spin = To(Random.VRand() * Random.FRandRange(4.f, 16.f));
    const FVector Axis = Random.VRand();
    Thing.Piece.turn = lowpoly::about(To(Axis), Random.FRandRange(0.f, 360.f));
    Thing.Piece.size = Size;
    Thing.Piece.wake();
    Thing.Ground = {To(At), {0, 0, 1}};
    Thing.Checked = At;
    Thing.Age = 0;
    Thing.Life = Random.FRandRange(9.f, 14.f);
    Thing.Shrink = 1;
    Pools[int32(Kind::Clod)]->SetCustomDataValue(Thing.Slot, 0, Random.FRand(), false);
    Pools[int32(Kind::Clod)]->SetCustomDataValue(Thing.Slot, 1, Turf, false);
}

void UGroundStir::Puff(const FVector& At, const FVector& Velocity, float Size, float Thick, bool bSnow)
{
    stir::Billow& Billow = Billows[NextBillow];
    Billow = {};
    Billow.at = To(At + FVector(0, 0, 5));
    Billow.vel = To(Velocity);
    Billow.size = Size;
    Billow.thick = Thick;
    Billow.life = Random.FRandRange(2.4f, 4.2f);
    Shown[DustPool][NextBillow] = FTransform(FRotator(0, Random.FRandRange(0.f, 360.f), 0), At, FVector(Size));
    Pools[DustPool]->SetCustomDataValue(NextBillow, 1, bSnow, false);
    NextBillow = (NextBillow + 1) % Billows.Num();
}

void UGroundStir::Planted(const UHorseWeathering::FPlant& Plant)
{
    using Weather::ESurface;
    for (auto& Cell : Cells)
        for (FThing& Thing : Cell.Value.Things)
            stir::shake(Thing.Piece, To(Plant.Hoof), Plant.bHeavy ? 1.3 : Plant.Force);
    if (!Plant.Horse.IsValid() || (Plant.Surface != ESurface::Trail && Plant.Surface != ESurface::Grass))
        return;
    const FVector Velocity = Plant.Horse->GetVelocity();
    const bool bTrail = Plant.Surface == ESurface::Trail, bSnow = Snow > .3f, bDry = Wet < .3f && !bSnow;
    const FVector Hoof = Plant.Hoof;
    if (Plant.bHeavy)
    {
        for (int32 I = 0; I < 3; ++I)
        {
            const FVector Out = FRotator(0, Random.FRandRange(0.f, 360.f), 0).Vector();
            Throw(Hoof + Out * 8, Out * Random.FRandRange(60.f, 170.f) + Velocity * .15f + FVector(0, 0, Random.FRandRange(110.f, 240.f)),
                  Random.FRandRange(.5f, 1.05f), bSnow ? 2 : !bTrail);
        }
        if (bDry || bSnow)
            for (int32 I = 0; I < 2; ++I)
            {
                const FVector Out = FRotator(0, Random.FRandRange(0.f, 360.f), 0).Vector();
                Puff(Hoof + Out * 10, Out * 150 + Velocity * .2f + FVector(0, 0, 30), Random.FRandRange(.5f, .7f), bTrail || bSnow ? .95f : .3f, bSnow);
            }
        return;
    }
    if (bTrail && bDry && Plant.Speed > 250)
    {
        // The hoof presses dust out to the sides and the horse's own air pulls it along.
        const float Pace = FMath::Clamp(Plant.Speed / 900.f, .25f, 1.2f);
        const FVector Out = FRotator(0, Random.FRandRange(0.f, 360.f), 0).Vector();
        Puff(Hoof, Out * 60 * Pace + Velocity * .12f + FVector(0, 0, 22 + 40 * Pace), .22f + .3f * Pace, .4f + .5f * Pace, false);
    }
}

void UGroundStir::Plough(FHorse& Horse, int32 Leg, uint8 Surface)
{
    const stir::Skid& Skid = Horse.Skids[Leg];
    if (Skid.run < 5)
        return;
    int32& Slot = Horse.Furrows[Leg];
    auto* Pool = Pools[FurrowPool].Get();
    const bool bNew = Slot < 0;
    if (bNew)
        Slot = NextFurrow, NextFurrow = (NextFurrow + 1) % FurrowCount;
    const FVector Start = From(Skid.from), End = From(Skid.to), Along = End - Start;
    stir::Ground Ground;
    if (!Floor((Start + End) / 2, 40, 60, Ground))
        return;
    const FQuat Align = FQuat::FindBetweenNormals(FVector::UpVector, From(Ground.normal)) * FRotator(0, Along.Rotation().Yaw, 0).Quaternion();
    const float Length = 1 + Along.Size2D() / PrintLength;
    Pool->UpdateInstanceTransform(Slot, FTransform(Align, From(Ground.at) + From(Ground.normal) * .5, FVector(Length, 1.15, 1)), true, true, true);
    Pool->SetCustomDataValue(Slot, 0, GetWorld()->GetTimeSeconds(), false);
    Pool->SetCustomDataValue(Slot, 1, Snow > .25f ? 2 : Wet > .3f || Surface == uint8(Weather::ESurface::Grass) ? 1 : 0, false);
    Pool->SetCustomDataValue(Slot, 2, FurrowLife, true);
}

void UGroundStir::Ride(AHorseRunner& Runner, const FAir& Air, float Dt)
{
    auto* Mesh = Runner.FindComponentByClass<UNaqeebMesh>();
    if (!Mesh || Dt <= 0)
        return;
    FHorse& Horse = Horses.FindOrAdd(&Runner);
    const auto& Hooves = Mesh->GetHooves();
    const FVector Middle = Runner.GetActorLocation(), Velocity = Runner.GetVelocity();
    const float Speed = Velocity.Size2D();
    // A correction or a teleport moves the hooves without a stride.
    const bool bJumped = !Horse.bKnown || FVector::Dist(Middle, Horse.Last) > 60 + Speed * Dt * 2.5f;
    for (int32 Leg = 0; Leg < 4; ++Leg)
    {
        const ride::Hoof& Hoof = Hooves[Leg];
        const FVector At = From(Hoof.at), Was = Horse.Hooves[Leg];
        const bool bLifted = Horse.bPlanted[Leg] && !Hoof.planted;
        Horse.Hooves[Leg] = At;
        Horse.bPlanted[Leg] = Hoof.planted;
        if (bJumped)
        {
            Horse.Skids[Leg] = {};
            Horse.Furrows[Leg] = -1;
            continue;
        }
        if (FVector::DistSquared(At, Was) > 4)
            for (auto& Cell : Cells)
                for (FThing& Thing : Cell.Value.Things)
                    if (FMath::Abs(Thing.Piece.at.x - At.X) < 120 && FMath::Abs(Thing.Piece.at.y - At.Y) < 120)
                        stir::kick(Thing.Piece, To(Was), To(At), Dt);

        const auto Surface = Weather::SurfaceAt(GetWorld(), At);
        const bool bSoft = Surface == Weather::ESurface::Grass || Surface == Weather::ESurface::Trail;
        const bool bTrail = Surface == Weather::ESurface::Trail, bSnow = Snow > .3f, bDry = Wet < .3f && !bSnow;
        const float Turf = bSnow ? 2 : !bTrail;
        const FVector Way = Velocity.GetSafeNormal2D(), Side(-Way.Y, Way.X, 0);
        if (bLifted && bSoft && Speed > 430)
        {
            // Pushing off tears out what the toe dug into. The faster it goes, the more it throws.
            const float Hard = FMath::Clamp((Speed - 430) / 550, 0.f, 1.f);
            const int32 Count = (Random.FRand() < .35f + .6f * Hard) + (Random.FRand() < .7f * Hard);
            for (int32 I = 0; I < Count; ++I)
                Throw(Was, Way * -Random.FRandRange(60.f, 120 + 190 * Hard) + Side * Random.FRandRange(-60.f, 60.f) +
                               FVector(0, 0, Random.FRandRange(130.f, 190 + 170 * Hard)),
                      Random.FRandRange(.4f, .75f + .35f * Hard), Turf);
        }
        const int32 Throws = Horse.Skids[Leg].drag(To(At), Hoof.slip, Hoof.planted && bSoft, Dt);
        if (Horse.Skids[Leg].run <= 0)
            Horse.Furrows[Leg] = -1;
        else
            Plough(Horse, Leg, uint8(Surface));
        for (int32 I = 0; I < Throws; ++I)
        {
            // What a sliding hoof cuts goes where the hoof is going.
            const FVector Slide = (At - Was).GetSafeNormal2D() * FMath::Min(float(Hoof.slip), 600.f);
            if (I == 0)
                Throw(At + Slide.GetSafeNormal2D() * 6, Slide * Random.FRandRange(.35f, .8f) + Side * Random.FRandRange(-70.f, 70.f) +
                                                            FVector(0, 0, Random.FRandRange(60.f, 170.f)),
                      Random.FRandRange(.4f, .95f), Turf);
            if (bDry || bSnow)
                Puff(At, Slide * .45f + FVector(0, 0, 26), Random.FRandRange(.4f, .65f), bTrail || bSnow ? .9f : .32f, bSnow);
        }
    }
    Horse.Last = Middle;
    Horse.bKnown = true;
}

void UGroundStir::Blow(const FAir& Air, float Dt)
{
    Dust = 0;
    auto* Pool = Pools[DustPool].Get();
    for (int32 I = 0; I < Billows.Num(); ++I)
    {
        stir::Billow& Billow = Billows[I];
        FTransform& Place = Shown[DustPool][I];
        if (!Billow.alive())
        {
            if (Billow.life > 0)
            {
                Billow.life = 0;
                Place = StirHidden;
                bDirty[DustPool] = true;
            }
            continue;
        }
        ++Dust;
        Billow.step(Air.At(Billow.at, .7), Billow.at.z - 4, Dt);
        const double Size = Billow.swell();
        // It spreads along the ground more than it climbs.
        Place.SetTranslation(From(Billow.at) + FVector(0, 0, Size * 6));
        Place.SetScale3D(FVector(Size, Size, Size * Billow.flat()));
        Pool->SetCustomDataValue(I, 0, float(Billow.shade()), false);
        bDirty[DustPool] = true;
    }
}

void UGroundStir::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(DeltaTime, TickType, Tick);
    UWorld* World = GetWorld();
    const APlayerController* Player = World->GetFirstPlayerController();
    if (!Player || Pools.Num() <= FurrowPool)
        return;
    FVector View;
    FRotator Unused;
    Player->GetPlayerViewPoint(View, Unused);
    if (!bListening)
        if (auto* Weathering = UHorseWeathering::Find(World))
        {
            bListening = true;
            Weathering->Planted.AddUObject(this, &UGroundStir::Planted);
        }

    const float Dt = FMath::Min(DeltaTime, .1f);
    FAir Air;
    Air.bWeather = Weather::Now(World, Air.Now);
    Wet = Air.bWeather ? Air.Now.Ground.Wet : 0;
    Snow = Air.bWeather ? Air.Now.Ground.Snow : 0;
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (FVector::Dist2D(It->GetActorLocation(), View) < Forget + 600)
            Air.Horses.Emplace(It->GetActorLocation(), It->GetVelocity());

    Scatter(View);
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (FVector::Dist2D(It->GetActorLocation(), View) < Forget + 600)
            Ride(**It, Air, Dt);
    for (auto It = Horses.CreateIterator(); It; ++It)
        if (!It.Key().IsValid())
            It.RemoveCurrent();

    Active = 0;
    const AGameStateBase* Game = World->GetGameState();
    const double Shared = Game ? Game->GetServerWorldTimeSeconds() : World->GetTimeSeconds();
    // Under deep snow small things are out of sight.
    const float Buried = 1 - FMath::SmoothStep(.35f, .7f, Snow);
    for (auto& Cell : Cells)
        for (FThing& Thing : Cell.Value.Things)
        {
            stir::Piece& Piece = Thing.Piece;
            if (Thing.Crown.Z != 0)
            {
                // Now and then the tree lets go of it. Everyone sees the same one fall.
                const int64 Falls = FMath::FloorToInt64(Shared / (110 + 150 * stir::part(Thing.Hash, 8)) + stir::part(Thing.Hash, 7));
                if (Thing.Falls == 0)
                    Thing.Falls = Falls;
                else if (Falls != Thing.Falls)
                {
                    Thing.Falls = Falls;
                    if (Piece.asleep && FVector::Dist(From(Piece.at), View) > 350)
                    {
                        Piece.at = To(Thing.Crown) + stir::Vec{0, 0, 30};
                        Piece.vel = {};
                        Piece.spin = To(FVector(stir::part(Thing.Hash, 9) - .5, stir::part(Thing.Hash, 10) - .5, .2) * 6);
                        Piece.touching = false;
                        Thing.Checked = FVector(1e9);
                        Thing.Shrink = 1;
                        Piece.wake();
                    }
                }
            }
            if (Piece.asleep && Piece.kind == Kind::Leaf && Thing.Shrink > 0 && length(Air.At(Piece.at, .35)) > stir::kLeafLift)
            {
                Piece.wake();
                Piece.spin = To(FVector(stir::part(Thing.Hash, 9) - .5, stir::part(Thing.Hash, 10) - .5, stir::part(Thing.Hash, 11) - .5) * 14);
            }
            const float Shrink = Thing.Shrink > 0 ? FMath::Max(Buried, .02f) : 0;
            if (Piece.asleep && FMath::IsNearlyEqual(Shrink, Thing.Shrink, .01f))
                continue;
            Thing.Shrink = Shrink;
            if (Piece.asleep)
                Show(Thing);
            else
            {
                ++Active;
                Move(Thing, Air, Dt);
            }
        }
    for (FThing& Clod : Clods)
    {
        if (Clod.Life <= 0)
            continue;
        Clod.Age += Dt;
        // It crumbles into the ground it came from.
        const float Left = Clod.Life - Clod.Age;
        if (Left <= 0)
            Clod.Life = 0, Clod.Shrink = 0;
        else if (Clod.Shrink > 0)
            Clod.Shrink = FMath::Clamp(Left / 1.5f, .02f, 1.f);
        if (Clod.Life > 0 && !Clod.Piece.asleep)
        {
            ++Active;
            Move(Clod, Air, Dt);
        }
        else if (Left < 1.5f)
            Show(Clod);
    }
    Blow(Air, Dt);

    for (int32 K = 0; K <= DustPool; ++K)
        if (bDirty[K])
        {
            Pools[K]->BatchUpdateInstancesTransforms(0, Shown[K], true, true, true);
            bDirty[K] = false;
        }
}
