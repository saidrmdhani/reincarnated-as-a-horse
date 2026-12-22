#include "Features/Falaj/Falaj.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/BoxComponent.h"
#include "Components/TextRenderComponent.h"
#include "EngineUtils.h"
#include "Features/DateGrove/DateGrove.h"
#include "Features/Falaj/FalajFlow.h"
#include "Features/PineValley/ValleyGround.h"
#include "Foundation/LowPolyMesh.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "ProceduralMeshComponent.h"

namespace FalajArt
{
using namespace lowpoly;

// Offsets in centimetres from the tray in the level clearing.
constexpr Vec Head{-820, 730, 73}, Junction{-610, 412, 47};
constexpr Vec FieldTurn{-492, 347, 33}, FieldEnd{-385, 257, 21};
constexpr Vec WheelTurn{-842, 461, 33}, WheelEnd{-1020, 385, 23}, Tail{-1310, 574, 13};
constexpr Vec GateStand{-604, 208, 0}, WheelStand{-1120, 155, 0};
constexpr Vec Axle{-1020, 385, 153}, Tower{-1340, 658, 0};
constexpr double WheelRadius = 132, WheelRate = 74, UseReach = 238, GateInterval = 0.8;
constexpr uint16 Supply = 180;

void Brick(Shape& Shape, Vec Centre, Vec Half, uint32 Colour, double Yaw = 0)
{
    const Quat Turn = about({0, 0, 1}, Yaw);
    const Vec Points[] = {{-1,-1,-1}, {1,-1,-1}, {1,1,-1}, {-1,1,-1}, {-1,-1,1}, {1,-1,1}, {1,1,1}, {-1,1,1}};
    Vec P[8];
    for (int I = 0; I < 8; ++I)
        P[I] = Centre + Turn.turn({Points[I].x * Half.x, Points[I].y * Half.y, Points[I].z * Half.z});
    constexpr int Sides[][4] = {{0,1,2,3}, {4,5,6,7}, {0,1,5,4}, {1,2,6,5}, {2,3,7,6}, {3,0,4,7}};
    for (const auto& Q : Sides)
    {
        outward(Shape, P[Q[0]], P[Q[1]], P[Q[2]], Centre, paint(Colour));
        outward(Shape, P[Q[0]], P[Q[2]], P[Q[3]], Centre, paint(Colour));
    }
}

void Ribbon(Shape& Mesh, Vec A, Vec B, double HalfWidth, uint32 Tint)
{
    const Vec Side = unit({A.y - B.y, B.x - A.x, 0}) * HalfWidth;
    face(Mesh, A - Side, B + Side, B - Side, paint(Tint));
    face(Mesh, A - Side, A + Side, B + Side, paint(Tint));
}

void Channel(Shape& Stone, Shape& Water, Vec A, Vec B)
{
    const double Yaw = FMath::RadiansToDegrees(FMath::Atan2(B.y - A.y, B.x - A.x));
    const double Span = std::hypot(B.x - A.x, B.y - A.y);
    const Vec Side = unit({A.y - B.y, B.x - A.x, 0});
    const Vec Middle = (A + B) * .5;
    Brick(Stone, Middle + Vec{0, 0, -38}, {Span * .5 + 10, 52, 25}, 0x9c7957, Yaw);
    const int Count = FMath::CeilToInt(Span / 72);
    for (int I = 0; I < Count; ++I)
    {
        const Vec At = A + (B - A) * ((I + .5) / Count);
        for (int Sign : {-1, 1})
            Brick(Stone, At + Side * (Sign * 43) + Vec{0, 0, -7}, {Span / (2 * Count) + 1, 11, 24},
                  I % 3 ? 0xbb976c : 0xd3b98b, Yaw);
    }
    Ribbon(Water, A, B, 34, 0x72bab1);
    Ribbon(Water, A + Side * 11 + Vec{0, 0, 1}, B + Side * 9 + Vec{0, 0, 1}, 5, 0xb2d9ba);
}

void WaterWheel(Shape& Mesh)
{
    // Construct in the XY plane, then stand the wheel up about its axle.
    for (int I = 0; I < 12; ++I)
    {
        const double Angle = I * 30.;
        const Vec Rim = rim({}, WheelRadius - 11, Angle);
        const Vec Next = rim({}, WheelRadius - 11, Angle + 30);
        const Vec Mid = (Rim + Next) * .5;
        for (double Side : {-28., 28.})
            Brick(Mesh, Mid + Vec{0, 0, Side}, {32, 8, 7}, 0x68412a, Angle + 105);
        Brick(Mesh, Rim, {13, 8, 43}, I % 2 ? 0xa2633a : 0x865334, Angle);
        if (I % 2 == 0)
            Brick(Mesh, Rim * .5, {WheelRadius * .5, 5, 6}, 0xb8834c, Angle);
    }
    tube(Mesh, {0,0,-52}, 23, {0,0,52}, 23, 10, 0, paint(0x805438), true);
    const Quat Upright = about({1, 0, 0}, 90);
    for (auto& Corner : Mesh)
    {
        Corner.at = Upright.turn(Corner.at);
        Corner.normal = Upright.turn(Corner.normal);
    }
}

double Clock(const UWorld& World)
{
    const auto* State = World.GetGameState();
    return State ? State->GetServerWorldTimeSeconds() : World.GetTimeSeconds();
}
} // namespace FalajArt

AFalaj::AFalaj()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("FalajRoot")));
    Works = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("StoneAndWater"));
    Wheel = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Wheel"));
    Gates = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("SluiceBoards"));
    for (auto* Mesh : {Works.Get(), Wheel.Get(), Gates.Get()})
    {
        Mesh->SetupAttachment(RootComponent);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    }
    Wheel->SetRelativeLocation(LowPolyMesh::ToUnreal(FalajArt::Axle));
    auto* TowerBase = CreateDefaultSubobject<UBoxComponent>(TEXT("TowerFootprint"));
    TowerBase->SetupAttachment(RootComponent);
    TowerBase->SetRelativeLocation(LowPolyMesh::ToUnreal(FalajArt::Tower) + FVector(0, 0, 195));
    TowerBase->InitBoxExtent(FVector(100, 93, 258));
    TowerBase->SetCollisionProfileName(TEXT("BlockAll"));
    TowerBase->SetGenerateOverlapEvents(false);
}

void AFalaj::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AFalaj, bWheelOutlet);
    DOREPLIFETIME(AFalaj, ChangedAt);
    DOREPLIFETIME(AFalaj, HeldAngle);
}

AFalaj* AFalaj::Find(UWorld& World)
{
    TActorIterator<AFalaj> It(&World);
    return It ? *It : nullptr;
}

FVector AFalaj::GateApproach() const { return GetActorLocation() + LowPolyMesh::ToUnreal(FalajArt::GateStand); }
FVector AFalaj::WheelApproach() const { return GetActorLocation() + LowPolyMesh::ToUnreal(FalajArt::WheelStand); }
FQuat AFalaj::WheelRotation() const { return Wheel->GetRelativeRotation().Quaternion(); }

bool AFalaj::CanOperate(const AHorseRunner& Horse) const
{
    const FVector Gate = GetActorLocation() + LowPolyMesh::ToUnreal(FalajArt::Junction);
    return Horse.GetCharacterMovement()->IsMovingOnGround() &&
        FVector::DistSquared(Gate, Horse.GetActorLocation()) <= FMath::Square(FalajArt::UseReach);
}

double AFalaj::AngleAt(double Now) const
{
    const double Turned = PowersWheel() ? FMath::Max(0., Now - ChangedAt) * FalajArt::WheelRate : 0.;
    return FMath::Fmod(HeldAngle + Turned, 360.);
}

void AFalaj::Operate(AHorseRunner& Horse)
{
    if (!HasAuthority())
        return;
    if (!CanOperate(Horse))
    {
        UE_LOG(LogTemp, Display, TEXT("Falaj refused: horse out of grounded reach"));
        return;
    }
    const double Now = FalajArt::Clock(*GetWorld());
    if (ChangedAt != 0 && Now - ChangedAt < FalajArt::GateInterval)
        return;
    HeldAngle = AngleAt(Now);
    ChangedAt = Now;
    bWheelOutlet = !bWheelOutlet;
    OnRep_Outlet();
    ForceNetUpdate();
    UE_LOG(LogTemp, Display, TEXT("Falaj accepted: %s outlet"), bWheelOutlet ? TEXT("wheel") : TEXT("grove"));
}

void AFalaj::BeginPlay()
{
    Super::BeginPlay();
    const bool bRender = FApp::CanEverRender();
    SetActorTickEnabled(bRender);
    if (bRender)
        Build();
}

void AFalaj::Build()
{
    using namespace FalajArt;
    Shape Stone, SupplyWater, GroveWater, WheelWater, Rotor, BoardGrove, BoardWheel;
    Channel(Stone, SupplyWater, Head, Junction);
    Channel(Stone, GroveWater, Junction, FieldTurn);
    Channel(Stone, GroveWater, FieldTurn, FieldEnd);
    Channel(Stone, WheelWater, Junction, WheelTurn);
    Channel(Stone, WheelWater, WheelTurn, WheelEnd);
    Channel(Stone, WheelWater, WheelEnd, Tail);
    for (double Side : {-1., 1.})
    {
        Brick(Stone, Head + Vec{0, 69 * Side, -2}, {102, 24, 66}, 0xad875e, -20);
        Brick(Stone, WheelEnd + Vec{0, 69 * Side, 57}, {59, 19, 76}, 0xb08b65);
        Brick(Stone, Junction + Vec{36 * Side, 0, 40}, {8, 8, 62}, 0x79522d);
    }
    Brick(Stone, Head + Vec{-72, 22, 25}, {29, 73, 68}, 0xbf9e70, -20);
    Brick(Stone, Junction + Vec{0, 0, 103}, {50, 10, 8}, 0x8e6037);
    Brick(BoardGrove, Junction + Vec{33, 55, 13}, {44, 7, 36}, 0x70452b, -8);
    Brick(BoardWheel, Junction + Vec{40, -18, 12}, {7, 46, 35}, 0x70452b, 54);
    WaterWheel(Rotor);

    const double TowerZ = PineValley::GroundHeight(FVector2D(GetActorLocation().X + Tower.x, GetActorLocation().Y + Tower.y));
    const Vec Foot = Tower + Vec{0, 0, TowerZ - 18};
    Brick(Stone, Foot + Vec{0, 0, 144}, {101, 94, 183}, 0xb4946d);
    Brick(Stone, Foot + Vec{0, 0, 330}, {109, 103, 15}, 0xd2b48a);
    for (int X : {-80, 0, 80})
        for (int Y : {-85, 85})
            Brick(Stone, Foot + Vec{double(X), double(Y), 360}, {16, 16, 18}, 0xc4a173);
    Brick(Stone, Foot + Vec{-23, -94.5, 46}, {25, 1, 64}, 0x553a28);
    Brick(Stone, Foot + Vec{42, -94.5, 242}, {6, 1, 17}, 0x553a28);
    for (int I = 0; I < 5; ++I)
    {
        const Vec At = FieldEnd + Vec{-12 + I * 29., 35, -16};
        tube(Stone, At, 18, At + Vec{0, 0, 8}, 24, 6, 0, paint(0x826043), true);
        tube(Stone, At + Vec{0, 0, 8}, 2, At + Vec{0, 0, 24 + I % 2 * 6.}, 14, 5, 25, paint(0x7a973e), true);
    }

    for (int I = 0; I < 5; ++I)
    {
        const Vec At = GateStand + Vec{-70. * I, -9. - 15 * (I % 2), 1};
        Brick(Stone, At, {24 + 5. * (I % 3), 47, 6}, I % 2 ? 0xb39b71 : 0xceba90, -7 + I * 4);
    }
    auto* Colour = LowPolyMesh::Paint();
    LowPolyMesh::AddSection(*Works, 0, Stone, Colour);
    LowPolyMesh::AddSection(*Works, 1, SupplyWater, Colour);
    LowPolyMesh::AddSection(*Works, 2, GroveWater, Colour);
    LowPolyMesh::AddSection(*Works, 3, WheelWater, Colour);
    LowPolyMesh::AddSection(*Wheel, 0, Rotor, Colour);
    LowPolyMesh::AddSection(*Gates, 0, BoardGrove, Colour);
    LowPolyMesh::AddSection(*Gates, 1, BoardWheel, Colour);
    Prompt = NewObject<UTextRenderComponent>(this);
    Prompt->SetupAttachment(RootComponent);
    Prompt->SetRelativeLocation(LowPolyMesh::ToUnreal(Junction) + FVector(0, 0, 145));
    Prompt->SetHorizontalAlignment(EHTA_Center);
    Prompt->SetWorldSize(23);
    Prompt->SetTextRenderColor(FColor(255, 224, 166));
    Prompt->SetCastShadow(false);
    Prompt->SetVisibility(false);
    LowPolyMesh::SetCaptionMaterial(*Prompt);
    Prompt->RegisterComponent();
    OnRep_Outlet();
}

void AFalaj::OnRep_Outlet()
{
    if (!Prompt)
        return;
    const auto Flow = falaj::route(FalajArt::Supply, bWheelOutlet ? falaj::Outlet::Wheel : falaj::Outlet::Grove);
    Works->SetMeshSectionVisible(2, Flow.groveLitresPerMinute > 0);
    Works->SetMeshSectionVisible(3, Flow.wheelLitresPerMinute > 0);
    Gates->SetMeshSectionVisible(0, Flow.powersWheel());
    Gates->SetMeshSectionVisible(1, !Flow.powersWheel());
    Prompt->SetText(FText::FromString(bWheelOutlet ? TEXT("U  |  Water the grove") : TEXT("U  |  Turn the wheel")));
}

void AFalaj::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    Wheel->SetRelativeRotation(FQuat(FVector::YAxisVector, FMath::DegreesToRadians(AngleAt(FalajArt::Clock(*GetWorld())))));
    auto* PC = GetWorld()->GetFirstPlayerController();
    const auto* Horse = PC ? Cast<AHorseRunner>(PC->GetPawn()) : nullptr;
    const bool Visible = Horse && PC->PlayerCameraManager && CanOperate(*Horse) && !PC->bShowMouseCursor;
    Prompt->SetVisibility(Visible);
    if (Visible)
    {
        FRotator Face = (PC->PlayerCameraManager->GetCameraLocation() - Prompt->GetComponentLocation()).Rotation();
        Face.Pitch = 0;
        Prompt->SetWorldRotation(Face);
    }
}

UFalajRider::UFalajRider()
{
    PrimaryComponentTick.bCanEverTick = true;
}

void UFalajRider::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTick)
{
    Super::TickComponent(DeltaTime, TickType, ThisTick);
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    if (Horse->IsLocallyControlled())
        if (auto* PC = Cast<APlayerController>(Horse->GetController());
            PC && !PC->bShowMouseCursor && PC->WasInputKeyJustPressed(EKeys::U))
            if (auto* Works = AFalaj::Find(*GetWorld()); Works && Works->CanOperate(*Horse))
                ServerOperate();
}

void UFalajRider::ServerOperate_Implementation()
{
    if (auto* Works = AFalaj::Find(*GetWorld()))
        Works->Operate(*CastChecked<AHorseRunner>(GetOwner()));
}

void UFalajFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() != NM_Client && UWorld::RemovePIEPrefix(World.GetMapName()) == TEXT("PineTrail"))
        if (const auto Spot = ADateGrove::Spot(World.GetMapName()))
            World.SpawnActor<AFalaj>(AFalaj::StaticClass(), FTransform(*Spot));
}

void UFalajFeature::HorseReady(AHorseRunner& Horse)
{
    if (UWorld::RemovePIEPrefix(Horse.GetWorld()->GetMapName()) == TEXT("PineTrail"))
        AddReplicatedComponent<UFalajRider>(Horse);
}
