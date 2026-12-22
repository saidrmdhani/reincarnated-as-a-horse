#include "Features/PaddockToys/PaddockToys.h"
#include "Features/PaddockToys/Balance.h"
#include "Features/PaddockToys/Grip.h"
#include "Features/PaddockToys/ToyShapes.h"
#include "Features/PaddockField/PaddockField.h"
#include "Features/BreakawayRope/BreakawayRope.h"
#include "Components/BoxComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/LowPolyMesh.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "ProceduralMeshComponent.h"

namespace
{
UProceduralMeshComponent* DrawToy(APaddockToy& Toy, const lowpoly::Shape& Shape, FVector Offset = FVector::ZeroVector)
{
    auto* Mesh = NewObject<UProceduralMeshComponent>(&Toy);
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetupAttachment(Toy.GetRootComponent());
    Mesh->SetRelativeLocation(Offset);
    Mesh->RegisterComponent();
    LowPolyMesh::AddSection(*Mesh, 0, Shape, LowPolyMesh::Paint());
    return Mesh;
}

UPhysicalMaterial* Surface(UObject* Owner, float Friction)
{
    auto* Mat = NewObject<UPhysicalMaterial>(Owner);
    Mat->Friction = Mat->StaticFriction = Friction;
    Mat->Restitution = .04f;
    Mat->bOverrideFrictionCombineMode = true;
    Mat->FrictionCombineMode = EFrictionCombineMode::Min;
    return Mat;
}
}

APaddockToy::APaddockToy()
{
    bReplicates = bAlwaysRelevant = true;
    SetReplicateMovement(true);
    SetNetUpdateFrequency(45);
    PrimaryActorTick.bCanEverTick = true;
    Body = CreateDefaultSubobject<UBoxComponent>(TEXT("Load"));
    SetRootComponent(Body);
    Body->SetCollisionProfileName(TEXT("PhysicsActor"));
    Body->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
    Body->SetGenerateOverlapEvents(false);
    Body->CanCharacterStepUpOn = ECB_Yes;
}

void APaddockToy::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(APaddockToy, Kind, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(APaddockToy, Number, COND_InitialOnly);
    DOREPLIFETIME(APaddockToy, Mouth);
    DOREPLIFETIME(APaddockToy, Brake);
}

void APaddockToy::BeginPlay()
{
    Super::BeginPlay();
    Home = GetActorTransform();
    PreviousPosition = Home.GetLocation();
    if (Kind == EPaddockToy::Plank)
    {
        Body->SetBoxExtent(FVector(450,132,8));
        Body->SetCollisionObjectType(ECC_WorldDynamic);
        if (FApp::CanEverRender())
        {
            DrawToy(*this, paddocktoys::plank());
            auto* Stand = DrawToy(*this, paddocktoys::fulcrum());
            Stand->SetAbsolute(false,true,false);
            Stand->SetWorldRotation(FRotator::ZeroRotator);
        }
        return;
    }
    const bool bCart = Kind == EPaddockToy::Cart;
    Body->SetBoxExtent(bCart ? FVector(170,108,8) : FVector(60,42,21));
    Body->SetPhysMaterialOverride(Surface(this, bCart ? .67f : .81f));
    Body->SetSimulatePhysics(true);
    if (bCart)
        BuildCart();
    else if (FApp::CanEverRender())
        DrawToy(*this, paddocktoys::bale(Number));
    Body->SetMassOverrideInKg(NAME_None, bCart ? 128.f : 21.f);
    Body->SetUseCCD(true);
    Body->SetPhysicsMaxAngularVelocityInDegrees(bCart ? 180.f : 410.f);
    Body->SetLinearDamping(bCart ? .27f : .42f);
    Body->SetAngularDamping(bCart ? 1.4f : 2.1f);
}

void APaddockToy::BuildCart()
{
    // Four round contact patches welded to one rigid body. Rims rotate independently
    // on rendered clients. The upper bed keeps its own high-friction material.
    auto* Iron = Surface(this, .065f);
    auto Join = [&](UShapeComponent* Part, FVector Center)
    {
        Part->SetCollisionProfileName(TEXT("PhysicsActor"));
        Part->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
        Part->SetGenerateOverlapEvents(false);
        Part->SetWorldTransform(FTransform(GetActorQuat(), GetActorTransform().TransformPosition(Center)));
        Part->RegisterComponent();
        Part->AttachToComponent(Body, FAttachmentTransformRules(EAttachmentRule::KeepWorld, true));
    };
    for (double Side : {-1.,1.})
    {
        for (double X : {-113.,113.})
        {
            const FVector Hub(X, Side*128, -18);
            auto* Round = NewObject<USphereComponent>(this);
            Round->InitSphereRadius(45);
            Round->SetPhysMaterialOverride(Iron);
            Join(Round,Hub);
            if (FApp::CanEverRender())
                Wheels.Add(DrawToy(*this, paddocktoys::wheel(), Hub));
        }
        auto* Rail = NewObject<UBoxComponent>(this);
        Rail->InitBoxExtent(FVector(165,6,20));
        Join(Rail,FVector(0,106*Side,28));
    }
    auto* Front = NewObject<UBoxComponent>(this);
    Front->InitBoxExtent(FVector(6,104,16));
    Join(Front,FVector(164,0,24));
    if (FApp::CanEverRender())
        DrawToy(*this, paddocktoys::cart());
}

int32 APaddockToy::GripCount() const
{
    return Kind == EPaddockToy::Plank ? 0 : Kind == EPaddockToy::Cart ? 2 : 1;
}

FVector APaddockToy::GripPoint(int32 Slot) const
{
    if (Kind != EPaddockToy::Cart)
        return GetActorLocation();
    return GetActorTransform().TransformPosition(Slot == 0 ? FVector(360,0,20) : FVector(0,154,30));
}

AHorseRunner* APaddockToy::Holder(int32 Slot) const
{
    return Slot == 0 ? Mouth.Get() : Slot == 1 ? Brake.Get() : nullptr;
}

bool APaddockToy::TakeGrip(int32 Slot, AHorseRunner* Horse)
{
    if (!HasAuthority() || !IsValid(Horse) || Slot < 0 || Slot >= GripCount() || IsValid(Holder(Slot))
        || Mouth == Horse || Brake == Horse)
        return false;
    (Slot == 0 ? Mouth : Brake) = Horse;
    Body->WakeAllRigidBodies();
    ForceNetUpdate();
    return true;
}

void APaddockToy::ReleaseGrip(AHorseRunner* Horse)
{
    if (!HasAuthority() || !Horse)
        return;
    if (Horse == Mouth)
        Mouth = nullptr;
    if (Horse == Brake)
        Brake = nullptr;
    ForceNetUpdate();
}

void APaddockToy::DriveGrip(AHorseRunner* Horse, FVector Muzzle)
{
    if (!HasAuthority() || !IsValid(Horse) || (Horse != Mouth && Horse != Brake))
        return;
    const FVector At = GripPoint(Horse == Mouth ? 0 : 1);
    const FVector V = Body->GetPhysicsLinearVelocityAtPoint(At);
    FVector Delta = Muzzle - At;
    if (Kind == EPaddockToy::Bale)
    {
        Delta += Horse->GetActorForwardVector()*55 + FVector(0,0,20);
        // Damped spring, including gravity compensation. Keep sweeps active against
        // the field, fences and other bodies even when the horse turns rapidly.
        const FVector Closing = Horse->GetVelocity() - V;
        const double Step = GetWorld()->GetDeltaSeconds();
        const FVector Accel(paddocktoys::carry(Delta.X, Closing.X, Step), paddocktoys::carry(Delta.Y, Closing.Y, Step),
                            paddocktoys::carry(Delta.Z, Closing.Z, Step) - GetWorld()->GetGravityZ());
        Body->AddForce(Accel.GetClampedToMaxSize(12500),NAME_None,true);
        Body->AddTorqueInRadians((GetActorUpVector() ^ FVector::UpVector)*50 - Body->GetPhysicsAngularVelocityInRadians()*8,NAME_None,true);
        return;
    }
    Delta.Z = 0;
    FVector Pull = Horse == Brake ? -V*11 : Delta*18 + (Horse->GetVelocity()-V)*6;
    Pull.Z = 0;
    Body->AddForceAtLocation(Pull.GetClampedToMaxSize(Horse == Brake ? 1250 : 930)*128,At);
}

void APaddockToy::Kick(FVector Impulse, FVector Contact)
{
    if (!HasAuthority())
        return;
    if (Kind == EPaddockToy::Plank)
    {
        const double Arm = GetActorTransform().InverseTransformPosition(Contact).X;
        Rate = FMath::Clamp(Rate - Arm * Impulse.Size() / 125000., -94.,94.);
    }
    else
        Body->AddImpulseAtLocation(Impulse.GetClampedToMaxSize(Kind == EPaddockToy::Bale ? 16500 : 36000),Contact);
}

void APaddockToy::Place(const FTransform& Where)
{
    UBreakawayRopeFeature::ReleaseFor(*this);
    Mouth = Brake = nullptr;
    if (Kind != EPaddockToy::Plank)
    {
        Body->SetPhysicsLinearVelocity(FVector::ZeroVector);
        Body->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
        Body->WakeAllRigidBodies();
    }
    SetActorTransform(Where,false,nullptr,ETeleportType::TeleportPhysics);
    PreviousPosition = Where.GetLocation();
    Rate = Tilt = 0;
    Supported.Reset();
    Falling.Reset();
    LastLaunch = -1;
    ForceNetUpdate();
}

void APaddockToy::ResetToy()
{
    if (HasAuthority())
        Place(Home);
}

bool APaddockToy::Rescue()
{
    if (!HasAuthority() || IsValid(Mouth) || IsValid(Brake) || Kind == EPaddockToy::Plank)
        return false;
    return ReturnClear(false);
}

bool APaddockToy::ReturnClear(bool bLost)
{
    // Never materialise inside another toy or rider. Local cart rescue only rights
    // the cart on this spot. A lost prop can use the neighbouring empty bays.
    const bool bCart = Kind == EPaddockToy::Cart;
    const FVector Extent = bCart ? FVector(180,176,71) : FVector(62,44,23);
    FCollisionQueryParams Query(SCENE_QUERY_STAT(ToyRecovery),false,this);
    const FQuat Facing = bLost ? Home.GetRotation() : FRotator(0,GetActorRotation().Yaw,0).Quaternion();
    const FVector Start = bCart && !bLost ? GetActorLocation() : Home.GetLocation();
    for (int32 I=0; I<(bCart && !bLost ? 1 : 9); ++I)
    {
        FVector Center = Start;
        if (I)
            Center += FRotator(0,I*45.,0).Vector()*(bCart ? 480 : 190);
        Center.Z = UPaddockFieldFeature::GroundZ(*GetWorld(),Center.X,Center.Y) + Extent.Z + 10;
        if (!GetWorld()->OverlapBlockingTestByChannel(Center,Facing,ECC_Pawn,FCollisionShape::MakeBox(Extent),Query))
        {
            Place(FTransform(Facing,Center));
            return true;
        }
    }
    return false;
}

void APaddockToy::Rock(float DeltaSeconds)
{
    // Read the top face in board space, so a rider standing on grass beside
    // the inclined board contributes no weight. Only the server changes angle.
    struct FLoad { AActor* Actor; double Arm; double Speed; double Weight; };
    TArray<FLoad,TInlineAllocator<12>> Loads;
    TSet<TWeakObjectPtr<AActor>> OnTop;
    TMap<TWeakObjectPtr<AActor>, double> NextFall;
    const FTransform Frame = GetActorTransform();
    auto Sample = [&](AActor* Actor, double Height, double Weight)
    {
        const FVector P = Frame.InverseTransformPosition(Actor->GetActorLocation() - FVector(0,0,Height));
        if (FMath::Abs(P.X) > 465 || FMath::Abs(P.Y) > 139 || P.Z < -5 || P.Z > 360)
            return;
        const double Down = FMath::Max(0., -Actor->GetVelocity().Z);
        if (P.Z > 21)
        {
            NextFall.Add(Actor,Down);
            return;
        }
        OnTop.Add(Actor);
        const double Speed = Supported.Contains(Actor) ? 0. : FMath::Max(Down, Falling.FindRef(Actor));
        Loads.Add({Actor,P.X,Speed,Weight});
    };
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        Sample(*It,It->GetSimpleCollisionHalfHeight(),1.);
    for (TActorIterator<APaddockToy> It(GetWorld()); It; ++It)
        if (It->CountsAsBalanceBale() && !It->Holder(0))
            Sample(*It,21,.16);
    Falling = MoveTemp(NextFall);
    Supported = MoveTemp(OnTop);
    double Moment = 0, Impact = 0;
    for (const auto& Load : Loads)
    {
        Moment += Load.Weight * Load.Arm / 340.;
        Impact += Load.Speed * Load.Weight * Load.Arm / 340.;
    }
    const double Now = GetWorld()->GetTimeSeconds();
    if (FMath::Abs(Impact) > 80 && Now - LastLaunch > .6)
    {
        Rate -= Impact * .19;
        for (const auto& Load : Loads)
        {
            if (Load.Speed > 170)
                continue;
            const double Up = paddocktoys::launch(340., FMath::Abs(Impact), FMath::Sign(Impact)*Tilt,
                                                  FMath::Sign(Impact)*Load.Arm, Load.Weight < 1);
            if (Up < 100)
                continue;
            if (auto* Horse = Cast<AHorseRunner>(Load.Actor))
                Horse->LaunchCharacter(FVector(0,0,Up),false,true);
            else if (auto* Hay = Cast<APaddockToy>(Load.Actor))
                Hay->Body->AddImpulse(FVector(0,0,Up),NAME_None,true);
            LastLaunch = Now;
        }
    }
    paddocktoys::rock(Tilt,Rate,Moment,DeltaSeconds);
    if (FMath::Abs(GetActorRotation().Pitch - Tilt) > .01)
        SetActorRotation(FRotator(Tilt,0,0));
}

void APaddockToy::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    const FVector At = GetActorLocation();
    if (Kind == EPaddockToy::Cart && !Wheels.IsEmpty())
    {
        WheelAngle = FMath::UnwindDegrees(WheelAngle + FMath::RadiansToDegrees((At-PreviousPosition).Dot(GetActorForwardVector())/45.));
        PreviousPosition = At;
        for (auto& Wheel : Wheels)
            Wheel->SetRelativeRotation(FRotator(-WheelAngle,0,0));
    }
    if (!HasAuthority())
        return;
    if (Kind == EPaddockToy::Plank)
        return Rock(DeltaSeconds);
    if (At.Z < -200 || At.X < -4800 || At.X > 3200 || FMath::Abs(At.Y) > 4500)
    {
        Mouth = Brake = nullptr;
        if (!ReturnClear(true))
            Body->SetPhysicsLinearVelocity(FVector::ZeroVector);
        return;
    }
    const FVector V = Body->GetPhysicsLinearVelocity();
    const double Max = Kind == EPaddockToy::Cart ? 1100 : 1450;
    if (V.SizeSquared() > Max*Max)
        Body->SetPhysicsLinearVelocity(V.GetClampedToMaxSize(Max));
    if (Kind == EPaddockToy::Cart && Body->IsAnyRigidBodyAwake())
    {
        // Resist broadside skids. Longitudinal drag remains low enough to coast.
        const FVector Axle = GetActorRightVector().GetSafeNormal2D();
        Body->AddForce(Axle * (-V.Dot(Axle)*3.5),NAME_None,true);
    }
}

void UPaddockToysFeature::HorseReady(AHorseRunner& Horse)
{
    if (!Horse.GetWorld()->GetSubsystem<UPaddockFieldFeature>())
        return;
    // Stock character push forces assume objects much heavier than a hay bale.
    auto* Movement = Horse.GetCharacterMovement();
    Movement->InitialPushForceFactor = 36;
    Movement->PushForceFactor = 24500;
    Movement->StandingDownwardForceScale = .45f;
}

void UPaddockToysFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_Client || !World.GetSubsystem<UPaddockFieldFeature>()
        || !APastureState::UsesBuiltInArena(World.GetMapName()))
        return;
    FString List;
    FParse::Value(FCommandLine::Get(), TEXT("PastureFeatures="), List, false);
    const bool bStress = IsListed(List,TEXT("PaddockStressProbe")) || FParse::Param(FCommandLine::Get(),TEXT("PaddockStress"));
    auto Spawn = [&](EPaddockToy Type, int32 Id, double X, double Y, double Offset)
    {
        const FVector At(X,Y,UPaddockFieldFeature::GroundZ(World,X,Y)+Offset);
        const FTransform Home(FRotator(0,Type == EPaddockToy::Cart && !bStress ? 180. : 0.,0),At);
        FActorSpawnParameters Params;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        Params.bDeferConstruction = true;
        if (auto* Toy = World.SpawnActor<APaddockToy>(APaddockToy::StaticClass(),Home,Params))
        {
            Toy->Kind = Type;
            Toy->Number = Id;
            Toy->FinishSpawning(Home);
        }
    };
    Spawn(EPaddockToy::Cart,1,-800,bStress ? -800 : 400,65);
    Spawn(EPaddockToy::Plank,1,700,-800,88);
    Spawn(EPaddockToy::Bale,1,-1350,0,23);
    Spawn(EPaddockToy::Bale,2,-680,bStress ? 650 : -520,23);
    Spawn(EPaddockToy::Bale,3,-680,bStress ? 650 : -520,67);
    if (bStress)
        Spawn(EPaddockToy::Bale,4,-800,-800,98);
    else
        Spawn(EPaddockToy::Bale,4,220,250,23);
    Spawn(EPaddockToy::Bale,5,1010,-800,120);
}
