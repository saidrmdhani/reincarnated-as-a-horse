#include "Features/George/George.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/BoxComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/George/Farmer.h"
#include "Features/George/FarmProps.h"
#include "Features/PaddockField/PaddockField.h"
#include "Features/PaddockMouth/PaddockMouth.h"
#include "Foundation/LowPolyMesh.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "ProceduralMeshComponent.h"

namespace
{
const TCHAR* const GeorgeChores[george::kChores] = {TEXT("Wake"),  TEXT("Feed"),  TEXT("Apples"), TEXT("Haul"),
                                                    TEXT("Fence"), TEXT("Lunch"), TEXT("Tidy"),   TEXT("Sleep")};
constexpr double GeorgeTouchMargin = 10;  // a still prop wakes when something comes this close
constexpr double GeorgeMovingToy = 25;    // cm/s a toy needs to wake a still prop it bumps
constexpr double GeorgeBodiesRange = 1500; // toys farther from the yard than this cannot get in his way
constexpr double GeorgeFarSight = 6000;   // beyond this, and unseen, he is posed less often
constexpr double GeorgeFarEvery = .5;
constexpr double GeorgeTreeTop = 260;
constexpr double GeorgeSink = 30; // collision boxes reach this far below the ground so a slope never shows a gap
constexpr double GeorgeCrateWall = 5, GeorgeCrateFloor = 11;

UBoxComponent* GeorgeBox(const AActor& Actor)
{
    return CastChecked<UBoxComponent>(Actor.GetRootComponent());
}

double GeorgeGround(const UWorld& World, double X, double Y)
{
    return UPaddockFieldFeature::GroundZ(World, X, Y);
}

FVector GeorgeOnGround(const UWorld& World, const george::Vec& At)
{
    return FVector(At.x, At.y, GeorgeGround(World, At.x, At.y) + At.z);
}

bool GeorgeRenders(const UWorld& World)
{
    return World.GetNetMode() != NM_DedicatedServer && FApp::CanEverRender();
}

// How heavy and how slippery each prop is. An apple rolls a little, a bucket and a toolbox stay put.
struct FGeorgeWeight
{
    float Kg, Linear, Angular;
};
FGeorgeWeight GeorgeWeightOf(int32 Which)
{
    if (george::isApple(Which))
        return {1.5f, 1.2f, 1.6f};
    return Which == george::Bucket ? FGeorgeWeight{4.f, .7f, 2.4f} : FGeorgeWeight{6.f, .7f, 2.4f};
}

FGeorgeNews GeorgeAnnounce(const george::State& State)
{
    FGeorgeNews News;
    News.Chore = static_cast<uint8>(State.chore);
    News.Act = static_cast<uint8>(State.act);
    News.Since = State.since;
    News.From = LowPolyMesh::ToUnreal(State.from);
    News.To = LowPolyMesh::ToUnreal(State.to);
    News.YawFrom = State.yawFrom;
    News.Yaw = State.yaw;
    News.Strode = State.strode;
    News.Gaze = LowPolyMesh::ToUnreal(State.gaze);
    News.Target = State.target;
    News.Carrying = State.carrying;
    News.bFed = State.fed;
    News.bMended = State.mended;
    News.Day = State.day;
    return News;
}

bool GeorgeSame(const FGeorgeNews& A, const FGeorgeNews& B)
{
    return A.Chore == B.Chore && A.Act == B.Act && A.Since == B.Since && A.From == B.From && A.To == B.To && A.YawFrom == B.YawFrom
        && A.Yaw == B.Yaw && A.Strode == B.Strode && A.Gaze == B.Gaze && A.Target == B.Target && A.Carrying == B.Carrying
        && A.bFed == B.bFed && A.bMended == B.bMended && A.Day == B.Day;
}

george::Chore GeorgeFirstChore()
{
    FString Name;
    if (!FParse::Value(FCommandLine::Get(), TEXT("GeorgeChore="), Name, false))
        return george::Chore::Sleep;
    for (int32 I = 0; I < george::kChores; ++I)
        if (Name.Equals(GeorgeChores[I], ESearchCase::IgnoreCase))
            return static_cast<george::Chore>(I);
    UE_LOG(LogTemp, Warning, TEXT("George: unknown -GeorgeChore=%s, starting with Sleep"), *Name);
    return george::Chore::Sleep;
}

UProceduralMeshComponent* GeorgeMesh(AActor& Owner, const lowpoly::Shape& Shape, bool bShadow)
{
    auto* Mesh = NewObject<UProceduralMeshComponent>(&Owner);
    Mesh->SetupAttachment(Owner.GetRootComponent());
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetCastShadow(bShadow);
    Mesh->RegisterComponent();
    LowPolyMesh::AddSection(*Mesh, 0, Shape, LowPolyMesh::Paint());
    return Mesh;
}

// Moves a yard shape from its own origin to a point in the world.
void GeorgeAppend(lowpoly::Shape& Into, const lowpoly::Shape& From, const george::Vec& By)
{
    for (lowpoly::Corner Corner : From)
    {
        Corner.at = Corner.at + By;
        Into.push_back(Corner);
    }
}

// Is Other close enough to a still prop to disturb it?
bool GeorgeReaches(const AGeorgeProp& Prop, const AActor& Other, bool bHorse)
{
    const FVector Extent = GeorgeBox(Prop)->GetScaledBoxExtent();
    const double Reach = FMath::Max(Extent.X, Extent.Y) + GeorgeTouchMargin;
    if (bHorse)
    {
        const FVector Local = Other.GetActorTransform().InverseTransformPositionNoScale(Prop.GetActorLocation());
        return FMath::Abs(Local.X) < 125 + Reach && FMath::Abs(Local.Y) < 35 + Reach && FMath::Abs(Local.Z) < 150;
    }
    return Other.GetComponentsBoundingBox().ExpandBy(Reach).IsInside(Prop.GetActorLocation());
}
} // namespace

// ---------------------------------------------------------------------------------------------
// AGeorgeProp

void AGeorgeProp::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AGeorgeProp, bStill);
}

void AGeorgeProp::BeginPlay()
{
    Super::BeginPlay();
    const int32 Id = FMath::Clamp(Which(), 0, george::kProps - 1);
    UBoxComponent* Box = GeorgeBox(*this);
    // The base class started it as a bale. Resize with simulation off, then let ApplyPhysics rebuild the body.
    Box->SetSimulatePhysics(false);
    Box->SetBoxExtent(LowPolyMesh::ToUnreal(george::extent(Id)));
    if (FApp::CanEverRender())
    {
        TArray<UProceduralMeshComponent*> Old;
        GetComponents(Old);
        for (UProceduralMeshComponent* Mesh : Old)
            Mesh->DestroyComponent();
        GeorgeMesh(*this, george::props::prop(Id), true);
    }
    const FGeorgeWeight Weight = GeorgeWeightOf(Id);
    Box->SetMassOverrideInKg(NAME_None, Weight.Kg);
    Box->SetLinearDamping(Weight.Linear);
    Box->SetAngularDamping(Weight.Angular);
    ApplyPhysics();
    Box->BodyInstance.UpdateMassProperties();
}

void AGeorgeProp::OnRep_ReplicatedMovement()
{
    // In his hands the position comes from Carry, not from the last update before he took it.
    if (!bCarried)
        Super::OnRep_ReplicatedMovement();
}

void AGeorgeProp::OnRep_Still()
{
    ApplyPhysics();
}

void AGeorgeProp::ApplyPhysics()
{
    UBoxComponent* Box = GeorgeBox(*this);
    const bool bSimulate = !bCarried && !bStill;
    if (bCarried)
    {
        // Simulation goes off before collision does, and collision comes on before simulation does.
        Box->SetSimulatePhysics(false);
        Box->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        return;
    }
    Box->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    if (Box->IsSimulatingPhysics() != bSimulate)
    {
        Box->SetSimulatePhysics(bSimulate);
        if (bSimulate)
            Box->WakeAllRigidBodies();
    }
}

void AGeorgeProp::SetStill(bool bNow)
{
    if (!HasAuthority() || bStill == bNow)
        return;
    bStill = bNow;
    ApplyPhysics();
    ForceNetUpdate();
}

void AGeorgeProp::SetCarried(bool bNow)
{
    if (bCarried == bNow)
        return;
    UBoxComponent* Box = GeorgeBox(*this);
    if (bNow && Box->IsSimulatingPhysics())
    {
        Box->SetPhysicsLinearVelocity(FVector::ZeroVector);
        Box->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
    }
    bCarried = bNow;
    if (HasAuthority())
    {
        // Clients place it themselves each frame, so the server stops sending where it was.
        SetReplicateMovement(!bNow);
        ForceNetUpdate();
    }
    ApplyPhysics();
}

void AGeorgeProp::Carry(const FTransform& Hand)
{
    if (!bCarried)
        return;
    UBoxComponent* Box = GeorgeBox(*this);
    if (Box->IsSimulatingPhysics()) // a late movement update can switch it back on
        Box->SetSimulatePhysics(false);
    SetActorTransform(Hand, false, nullptr, ETeleportType::TeleportPhysics);
}

void AGeorgeProp::PutDown(const FVector& At, bool bStillNow)
{
    if (!HasAuthority())
        return;
    UBoxComponent* Box = GeorgeBox(*this);
    if (Box->IsSimulatingPhysics())
    {
        Box->SetPhysicsLinearVelocity(FVector::ZeroVector);
        Box->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
    }
    bCarried = false;
    bStill = bStillNow;
    SetReplicateMovement(true);
    ApplyPhysics();
    // Upright, keeping the way it faced.
    const FVector Spot(At.X, At.Y, GeorgeGround(*GetWorld(), At.X, At.Y) + At.Z);
    SetActorLocationAndRotation(Spot, FRotator(0, GetActorRotation().Yaw, 0), false, nullptr, ETeleportType::TeleportPhysics);
    if (Box->IsSimulatingPhysics())
    {
        Box->SetPhysicsLinearVelocity(FVector::ZeroVector);
        Box->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
        Box->WakeAllRigidBodies();
    }
    ForceNetUpdate();
}

bool AGeorgeProp::WasTakenAway()
{
    const bool bWas = bTakenAway;
    bTakenAway = false;
    return bWas;
}

void AGeorgeProp::ResetToy()
{
    if (!HasAuthority())
        return;
    if (bCarried)
    {
        bTakenAway = true;
        bStill = true; // so it does not drop from his hand for a moment
        SetCarried(false);
    }
    Super::ResetToy();
    SetStill(true);
}

bool AGeorgeProp::Rescue()
{
    if (bCarried)
        return false;
    const bool bWasStill = bStill;
    SetStill(false); // it has to fall to the ground it is put on
    if (Super::Rescue())
        return true;
    SetStill(bWasStill);
    return false;
}

void AGeorgeProp::Kick(FVector Impulse, FVector Contact)
{
    if (bCarried)
        return;
    SetStill(false);
    // The base class sizes a kick for a 21 kg bale.
    Super::Kick(Impulse * FMath::Clamp(GeorgeBox(*this)->GetMass() / 21., .02, 1.), Contact);
}

void AGeorgeProp::Tick(float DeltaSeconds)
{
    if (bCarried) // the base class would send a prop in his hands back to its home
        return;
    Super::Tick(DeltaSeconds);
    if (HasAuthority() && bStill)
        WakeIfTouched();
}

void AGeorgeProp::WakeIfTouched()
{
    if (IsValid(Holder(0)))
        return SetStill(false);
    UWorld* World = GetWorld();
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        if (GeorgeReaches(*this, **It, true))
            return SetStill(false);
    for (TActorIterator<APaddockToy> It(World); It; ++It)
    {
        const AGeorgeProp* Other = Cast<AGeorgeProp>(*It);
        if (*It != this && !(Other && Other->IsCarried()) && It->GetVelocity().SizeSquared() > GeorgeMovingToy * GeorgeMovingToy
            && GeorgeReaches(*this, **It, false))
            return SetStill(false);
    }
}

// ---------------------------------------------------------------------------------------------
// AGeorge

AGeorge::AGeorge()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Ground")));
}

void AGeorge::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AGeorge, News);
}

AGeorge* AGeorge::Find(const UWorld* World)
{
    if (!World)
        return nullptr;
    TActorIterator<AGeorge> It(const_cast<UWorld*>(World));
    return It ? *It : nullptr;
}

double AGeorge::ServerNow(const UWorld& World)
{
    const auto* State = World.GetGameState();
    return State ? State->GetServerWorldTimeSeconds() : World.GetTimeSeconds();
}

AGeorgeProp* AGeorge::FindProp(const UWorld* World, int32 Which)
{
    if (!World)
        return nullptr;
    for (TActorIterator<AGeorgeProp> It(const_cast<UWorld*>(World)); It; ++It)
        if (It->Which() == Which)
            return *It;
    return nullptr;
}

george::State AGeorge::GetState() const
{
    george::State State;
    State.chore = static_cast<george::Chore>(News.Chore);
    State.act = static_cast<george::Act>(News.Act);
    State.since = News.Since;
    State.from = {News.From.X, News.From.Y, News.From.Z};
    State.to = {News.To.X, News.To.Y, News.To.Z};
    State.yawFrom = News.YawFrom;
    State.yaw = News.Yaw;
    State.strode = News.Strode;
    State.gaze = {News.Gaze.X, News.Gaze.Y, News.Gaze.Z};
    State.target = News.Target;
    State.carrying = News.Carrying;
    State.fed = News.bFed;
    State.mended = News.bMended;
    State.day = News.Day;
    return State;
}

void AGeorge::BeginPlay()
{
    Super::BeginPlay();
    if (HasAuthority())
    {
        Day.begin(ServerNow(*GetWorld()), GeorgeFirstChore());
        News = GeorgeAnnounce(Day.state);
    }
    if (GeorgeRenders(*GetWorld()))
        Build();
}

void AGeorge::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    UWorld* World = GetWorld();
    const double Now = ServerNow(*World);
    if (HasAuthority())
        Decide(Now);
    else if (News.From.IsZero() && News.To.IsZero())
        return; // nothing heard yet
    const george::State State = GetState();
    const george::Vec At = george::place(State, Now);
    SetActorLocationAndRotation(GeorgeOnGround(*World, {At.x, At.y, 0}), FRotator(0, george::facing(State, Now), 0));

    AGeorgeProp* Props[george::kProps] = {};
    for (TActorIterator<AGeorgeProp> It(World); It; ++It)
        if (const int32 Id = It->Which(); Id >= 0 && Id < george::kProps)
            Props[Id] = *It;
    const FTransform Self = GetActorTransform();
    for (int32 Id = 0; Id < george::kProps; ++Id)
    {
        AGeorgeProp* Prop = Props[Id];
        if (!Prop)
            continue;
        // A prop a horse holds never rides in his hand, whatever the news says.
        if (State.carrying == Id && !IsValid(Prop->Holder(0)))
        {
            if (!HasAuthority())
                Prop->SetCarried(true);
            if (Prop->IsCarried())
            {
                const george::Placed Hand = george::carry(State, Now);
                Prop->Carry(FTransform(LowPolyMesh::ToUnreal(Hand.turn), LowPolyMesh::ToUnreal(Hand.at)) * Self);
            }
        }
        else if (Prop->IsCarried())
            Prop->SetCarried(false);
    }
    if (Parts.Num() == george::kParts)
        Draw(Now);
}

george::Seen AGeorge::Look() const
{
    george::Seen Seen;
    UWorld* World = GetWorld();
    for (int32 Id = 0; Id < george::kProps; ++Id)
    {
        const george::Vec Home = george::home(Id);
        Seen.props[Id].at = {Home.x, Home.y, george::extent(Id).z}; // until it replicates
    }
    for (TActorIterator<AGeorgeProp> It(World); It; ++It)
    {
        const int32 Id = It->Which();
        if (Id < 0 || Id >= george::kProps)
            continue;
        const FVector At = It->GetActorLocation();
        george::Seen::Thing& Thing = Seen.props[Id];
        Thing.at = {At.X, At.Y, At.Z - GeorgeGround(*World, At.X, At.Y)};
        Thing.held = IsValid(It->Holder(0));
        Thing.lost = It->WasTakenAway();
    }
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
    {
        const FVector At = It->GetActorLocation();
        Seen.bodies.push_back({{At.X, At.Y, 0}, It->GetActorRotation().Yaw, 125, 35});
    }
    const FVector Yard(george::kYard.x, george::kYard.y, 0);
    for (TActorIterator<APaddockToy> It(World); It; ++It)
    {
        if (Cast<AGeorgeProp>(*It))
            continue;
        const FVector At = It->GetActorLocation();
        if (FVector::DistXY(At, Yard) > GeorgeBodiesRange)
            continue;
        const FVector Half = GeorgeBox(**It)->GetScaledBoxExtent();
        Seen.bodies.push_back({{At.X, At.Y, 0}, It->GetActorRotation().Yaw, FMath::Max(Half.X, 20.), FMath::Max(Half.Y, 20.)});
    }
    return Seen;
}

void AGeorge::Decide(double Now)
{
    UWorld* World = GetWorld();
    const george::Seen Seen = Look();
    for (const george::Order& Order : Day.step(Now, Seen))
    {
        AGeorgeProp* Prop = FindProp(World, Order.prop);
        if (!Prop)
            continue;
        if (Order.what == george::Order::Take)
        {
            if (IsValid(Prop->Holder(0)))
            {
                UE_LOG(LogTemp, Warning, TEXT("George: refused to take prop %d from a horse's mouth"), Order.prop);
                continue;
            }
            Prop->SetCarried(true);
        }
        else
            Prop->PutDown(FVector(Order.at.x, Order.at.y, Order.at.z), Order.still); // leaves his hands too
    }
    const FGeorgeNews Next = GeorgeAnnounce(Day.state);
    if (!GeorgeSame(News, Next))
    {
        News = Next;
        ForceNetUpdate();
    }
}

UProceduralMeshComponent* AGeorge::AddPart(const lowpoly::Shape& Shape, bool bShadow)
{
    UProceduralMeshComponent* Mesh = GeorgeMesh(*this, Shape, bShadow);
    Mesh->SetVisibility(false);
    return Mesh;
}

void AGeorge::Build()
{
    for (int32 I = 0; I < george::kParts; ++I)
        Parts.Add(AddPart(george::shape(static_cast<george::Part>(I)), I != george::EyesOpen && I != george::EyesShut));
    const UWorld& World = *GetWorld();
    RailBase = GeorgeOnGround(World, george::kLooseBay);
    OatsBase = GeorgeOnGround(World, george::kTrough);
    Rail = AddPart(george::props::rail());
    Oats = AddPart(george::props::oats());
    // They stand in the yard, not in his frame.
    Rail->SetAbsolute(true, true, true);
    Oats->SetAbsolute(true, true, true);
}

void AGeorge::Draw(double Now)
{
    const UWorld& World = *GetWorld();
    if (!WasRecentlyRendered(1.f))
    {
        double Away = 0;
        if (const APlayerController* Controller = World.GetFirstPlayerController(); Controller && Controller->PlayerCameraManager)
            Away = FVector::Dist(Controller->PlayerCameraManager->GetCameraLocation(), GetActorLocation());
        if (Away > GeorgeFarSight && Now < NextFarPose)
            return;
    }
    NextFarPose = Now + GeorgeFarEvery;
    const george::State State = GetState();
    const george::Body Body = george::figure(State, Now);
    auto Place = [](UProceduralMeshComponent& Part, const george::Placed& Placed, const FVector& Base, bool bRelative)
    {
        if (Part.IsVisible() != Placed.shown)
            Part.SetVisibility(Placed.shown);
        if (!Placed.shown)
            return;
        const FTransform Where(LowPolyMesh::ToUnreal(Placed.turn), LowPolyMesh::ToUnreal(Placed.at) + Base, FVector(Placed.size));
        if (bRelative)
            Part.SetRelativeTransform(Where);
        else
            Part.SetWorldTransform(Where);
    };
    for (int32 I = 0; I < george::kParts; ++I)
        Place(*Parts[I], Body[I], FVector::ZeroVector, true);
    if (Rail)
        Place(*Rail, george::props::railAt(State, Now), RailBase, false);
    if (Oats)
        Place(*Oats, george::props::oatsAt(State, Now), OatsBase, false);
}

// ---------------------------------------------------------------------------------------------
// UGeorgeFeature

void UGeorgeFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (!APastureState::UsesBuiltInArena(World.GetMapName()))
        return;
    if (!World.GetSubsystem<UPaddockFieldFeature>() || !World.GetSubsystem<UPaddockToysFeature>() || !World.GetSubsystem<UPaddockMouthFeature>())
    {
        UE_LOG(LogTemp, Warning, TEXT("George needs PaddockField, PaddockToys and PaddockMouth in -PastureFeatures. He stays out."));
        return;
    }
    BuildYard(World);
    if (World.GetNetMode() == NM_Client || AGeorge::Find(&World))
        return;
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    Params.bDeferConstruction = true;
    for (int32 Id = 0; Id < george::kProps; ++Id)
    {
        const george::Vec Home = george::home(Id), Size = george::extent(Id);
        const FTransform Where(FRotator::ZeroRotator, GeorgeOnGround(World, {Home.x, Home.y, Size.z}));
        if (auto* Prop = World.SpawnActor<AGeorgeProp>(AGeorgeProp::StaticClass(), Where, Params))
        {
            Prop->Number = Id + 1;
            Prop->FinishSpawning(Where);
            Prop->PutDown(FVector(Home.x, Home.y, Size.z), true);
        }
    }
    const FTransform Cot(FRotator(0, george::kLyingYaw, 0), GeorgeOnGround(World, george::kCot));
    if (auto* George = World.SpawnActor<AGeorge>(AGeorge::StaticClass(), Cot, Params))
        George->FinishSpawning(Cot);
}

void UGeorgeFeature::BuildYard(UWorld& World)
{
    auto* Yard = World.SpawnActor<AActor>();
    if (!Yard)
        return;
    auto* Root = NewObject<USceneComponent>(Yard);
    Yard->SetRootComponent(Root);
    Root->RegisterComponent();

    // The box reaches GeorgeSink below the ground and Top above it.
    auto Solid = [&](double X, double Y, double Yaw, double HalfX, double HalfY, double Top, double Bottom = -GeorgeSink)
    {
        auto* Box = NewObject<UBoxComponent>(Yard);
        Box->SetupAttachment(Root);
        Box->SetBoxExtent(FVector(HalfX, HalfY, (Top - Bottom) / 2));
        Box->SetRelativeTransform(FTransform(FRotator(0, Yaw, 0), FVector(X, Y, GeorgeGround(World, X, Y) + (Top + Bottom) / 2)));
        Box->SetCollisionProfileName(TEXT("BlockAll"));
        Box->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
        Box->RegisterComponent();
    };
    const std::vector<george::Block> Blocks = george::blocks();
    // The heights of george::blocks(), in its order: hut back wall, hut side walls, cot, trough, tree, crate, fence, stump.
    const double Tops[] = {george::kHutBack, george::kHutFront, george::kHutFront, george::kCotTop,   george::kTroughTop,
                           GeorgeTreeTop,    george::kCrateTop, george::kFenceTop,  george::kStumpTop};
    if (Blocks.size() != UE_ARRAY_COUNT(Tops))
    {
        UE_LOG(LogTemp, Warning, TEXT("George: the yard has %d solids, not %d. No collision built."), int32(Blocks.size()),
               int32(UE_ARRAY_COUNT(Tops)));
        return;
    }
    for (size_t I = 0; I < Blocks.size(); ++I)
    {
        const george::Block& B = Blocks[I];
        if (Tops[I] != george::kCrateTop)
            Solid(B.at.x, B.at.y, B.yaw, B.hx, B.hy, Tops[I]);
        else
        {
            // Open on top, so apples lie inside it: four walls and a floor.
            const double Wall = GeorgeCrateWall / 2, Out = B.hx - Wall;
            Solid(B.at.x - Out, B.at.y, B.yaw, Wall, B.hy, Tops[I]);
            Solid(B.at.x + Out, B.at.y, B.yaw, Wall, B.hy, Tops[I]);
            Solid(B.at.x, B.at.y - Out, B.yaw, B.hx, Wall, Tops[I]);
            Solid(B.at.x, B.at.y + Out, B.yaw, B.hx, Wall, Tops[I]);
            Solid(B.at.x, B.at.y, B.yaw, B.hx, B.hy, GeorgeCrateFloor);
        }
    }
    if (!GeorgeRenders(World))
        return;
    // Few components, grouped by place so each can still be culled alone.
    auto Group = [&](std::initializer_list<std::pair<lowpoly::Shape, george::Vec>> Shapes)
    {
        lowpoly::Shape All;
        for (const auto& [Shape, At] : Shapes)
            GeorgeAppend(All, Shape, {At.x, At.y, GeorgeGround(World, At.x, At.y)});
        GeorgeMesh(*Yard, All, true);
    };
    Group({{george::props::hut(), george::kHut}, {george::props::cot(), george::kCot}});
    Group({{george::props::tree(), george::kTree}});
    Group({{george::props::trough(), george::kTrough},
           {george::props::crate(), george::kCrate},
           {george::props::fence(), george::kFence},
           {george::props::stump(), george::kStump}});
}
