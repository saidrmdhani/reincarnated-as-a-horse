#include "Features/MudHoofprints/MudHoofprints.h"
#include "Features/MudHoofprints/MudRules.h"
#include "Features/PaddockField/PaddockField.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/LowPolyMesh.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "ProceduralMeshComponent.h"

namespace
{
// Off the main court, with space to pass on either side.
constexpr double MudX = mud::X, MudY = mud::Y, RadiusX = mud::RadiusX, RadiusY = mud::RadiusY;
bool Inside(const FVector& P)
{
    return mud::inside(P.X, P.Y);
}
void PaintMud(UStaticMeshComponent& Part, UObject* Owner, FLinearColor Colour)
{
    if (auto* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")))
        if (auto* Mat = UMaterialInstanceDynamic::Create(Base, Owner))
        {
            Mat->SetVectorParameterValue(TEXT("Color"), Colour);
            Part.SetMaterial(0, Mat);
        }
}
}

UMudCoat::UMudCoat() { SetIsReplicatedByDefault(true); }
void UMudCoat::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UMudCoat, bStained);
}
void UMudCoat::BeginPlay()
{
    Super::BeginPlay();
    if (!FApp::CanEverRender() || GetOwner()->GetNetMode() == NM_DedicatedServer) return;
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    if (!Horse) return;
    Mark = NewObject<UStaticMeshComponent>(Horse);
    Mark->SetupAttachment(Horse->GetMesh());
    Mark->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere")));
    Mark->SetRelativeLocation(FVector(0, 45, -20));
    Mark->SetRelativeScale3D(FVector(.54, .12, .34));
    Mark->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    PaintMud(*Mark, Horse, FLinearColor(.16f,.09f,.04f));
    Mark->RegisterComponent();
    OnRep_Stained();
}
void UMudCoat::OnRep_Stained() { if (Mark) Mark->SetVisibility(bStained); }
void UMudCoat::Stain()
{
    if (!GetOwner()->HasAuthority() || bStained) return;
    bStained = true; OnRep_Stained(); GetOwner()->ForceNetUpdate();
}
void UMudCoat::Clear()
{
    if (!GetOwner()->HasAuthority()) return;
    bStained = false; OnRep_Stained(); GetOwner()->ForceNetUpdate();
}

AMudPatch::AMudPatch()
{
    bReplicates = bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickInterval = .1f;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
}
void AMudPatch::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AMudPatch, Prints);
}
void AMudPatch::BeginPlay()
{
    Super::BeginPlay();
    if (!FApp::CanEverRender() || GetNetMode() == NM_DedicatedServer) return;
    auto* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    auto* Patch = NewObject<UProceduralMeshComponent>(this);
    Patch->SetupAttachment(GetRootComponent());
    Patch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Patch->RegisterComponent();
    // Follow the same sampled field as the collision rather than sinking the
    // far side of a large flat disk into a slope. The outer ring is the exact
    // ellipse used by Inside(), so the visible edge is the gameplay edge.
    lowpoly::Shape Surface;
    constexpr int Rings = 5, Segments = 32;
    const FVector Origin = GetActorLocation();
    auto Point = [&](int Ring, int Segment)
    {
        const double Angle = 2. * PI * Segment / Segments;
        const double Ratio = double(Ring) / Rings;
        const double X = RadiusX * Ratio * FMath::Cos(Angle);
        const double Y = RadiusY * Ratio * FMath::Sin(Angle);
        return lowpoly::Vec{X, Y, UPaddockFieldFeature::GroundZ(*GetWorld(), Origin.X + X, Origin.Y + Y) - Origin.Z + 2.};
    };
    for (int Ring = 0; Ring < Rings; ++Ring)
        for (int Segment = 0; Segment < Segments; ++Segment)
        {
            const auto A = Point(Ring, Segment), B = Point(Ring + 1, Segment);
            const auto C = Point(Ring + 1, Segment + 1), D = Point(Ring, Segment + 1);
            const auto Colour = lowpoly::paint(Ring == Rings - 1 ? 0x735332 : 0x654324);
            lowpoly::face(Surface, A, B, C, Colour);
            if (Ring) lowpoly::face(Surface, A, C, D, Colour);
        }
    LowPolyMesh::AddSection(*Patch, 0, Surface, LowPolyMesh::Paint());
    PrintMeshes = NewObject<UInstancedStaticMeshComponent>(this);
    PrintMeshes->SetupAttachment(GetRootComponent());
    PrintMeshes->SetStaticMesh(Sphere);
    PrintMeshes->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    PaintMud(*PrintMeshes, this, FLinearColor(.12f,.065f,.025f));
    PrintMeshes->RegisterComponent();
    SplashMeshes = NewObject<UInstancedStaticMeshComponent>(this);
    SplashMeshes->SetupAttachment(GetRootComponent());
    SplashMeshes->SetStaticMesh(Sphere);
    SplashMeshes->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    PaintMud(*SplashMeshes, this, FLinearColor(.23f,.14f,.07f));
    SplashMeshes->RegisterComponent();
    OnRep_Prints();
}
void AMudPatch::OnRep_Prints()
{
    if (!PrintMeshes) return;
    PrintMeshes->ClearInstances();
    for (const FVector& P : Prints)
        PrintMeshes->AddInstance(FTransform(FRotator::ZeroRotator, P, FVector(.20,.13,.025)), true);
}
void AMudPatch::Splash_Implementation(FVector_NetQuantize10 Position)
{
    if (!SplashMeshes) return;
    SplashMeshes->ClearInstances();
    for (int32 I = 0; I < 6; ++I)
    {
        const FVector Offset = FRotator(0, I * 60., 0).Vector() * (55. + (I % 2) * 25.) + FVector(0, 0, 10. + (I % 3) * 20.);
        SplashMeshes->AddInstance(FTransform(FRotator::ZeroRotator, FVector(Position) + Offset, FVector(.12,.12,.17)), true);
    }
    SplashUntil = GetWorld()->GetTimeSeconds() + .3;
}
void AMudPatch::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (SplashMeshes && SplashUntil > 0 && GetWorld()->GetTimeSeconds() >= SplashUntil)
    {
        SplashMeshes->ClearInstances();
        SplashUntil = 0;
    }
    if (!HasAuthority()) return;
    const double Now = GetWorld()->GetTimeSeconds();
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
    {
        AHorseRunner& Horse = **It;
        auto* Coat = Horse.FindComponentByClass<UMudCoat>();
        if (!Coat) continue;
        auto& Visit = Visits.FindOrAdd(&Horse);
        const FVector Position = Horse.GetActorLocation();
        const double Speed = Horse.GetVelocity().Size2D();
        const bool bInside = Inside(Position) && !Horse.GetCharacterMovement()->IsFalling();
        if (bInside && !Visit.bInside)
        {
            Visit.EntrySpeed = Speed;
            Visit.bSplashed = false;
            // One bounded impulse on entry, never a sustained loss of steering or friction loop.
            const FVector Direction = Horse.GetVelocity().GetSafeNormal2D();
            Horse.GetCharacterMovement()->AddImpulse(Direction * mud::drift(Speed), true);
            if (mud::intensity(Speed) >= .45) Coat->Stain();
        }
        if (bInside && !Visit.bSplashed && mud::splash(Visit.EntrySpeed, Visit.LastSpeed, Speed))
        {
            Visit.bSplashed = true;
            Coat->Stain();
            // Retain a little of the incoming direction only once on braking.
            // Steering and ordinary friction remain active throughout recovery.
            Horse.GetCharacterMovement()->AddImpulse(Visit.LastDirection * mud::brakingDrift(Visit.EntrySpeed), true);
            Splash(FVector_NetQuantize10(Position - FVector(0, 0, Horse.GetSimpleCollisionHalfHeight())));
            for (TActorIterator<AHorseRunner> Other(GetWorld()); Other; ++Other)
                if (&**Other != &Horse && FVector::DistSquared2D(Position, Other->GetActorLocation()) < FMath::Square(350.))
                    if (auto* OtherCoat = Other->FindComponentByClass<UMudCoat>()) OtherCoat->Stain();
        }
        if (Coat->IsStained() && Speed > 90 && !Horse.GetCharacterMovement()->IsFalling() && Now - Visit.LastPrint >= mud::PrintInterval)
        {
            Visit.LastPrint = Now;
            const FVector Side = Horse.GetActorRightVector() * (Visit.bRightPrint ? 30. : -30.);
            Visit.bRightPrint = !Visit.bRightPrint;
            FVector P = Position + Side;
            P.Z = UPaddockFieldFeature::GroundZ(*GetWorld(), P.X, P.Y) + 3.;
            if (Prints.Num() >= mud::MaxPrints) Prints.RemoveAt(0);
            Prints.Emplace(P);
            OnRep_Prints();
            ForceNetUpdate();
        }
        Visit.bInside = bInside;
        Visit.LastSpeed = Speed;
        if (Speed > 1.) Visit.LastDirection = Horse.GetVelocity().GetSafeNormal2D();
    }
    for (auto It = Visits.CreateIterator(); It; ++It)
        if (!It.Key().IsValid()) It.RemoveCurrent();
}
void AMudPatch::ResetMud()
{
    if (!HasAuthority()) return;
    Visits.Empty(); Prints.Empty(); OnRep_Prints(); ForceNetUpdate();
    ClearSplash();
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        if (auto* Coat = It->FindComponentByClass<UMudCoat>()) Coat->Clear();
}
void AMudPatch::ClearSplash_Implementation()
{
    if (SplashMeshes) SplashMeshes->ClearInstances();
    SplashUntil = 0;
}
void UMudHoofprintsFeature::HorseReady(AHorseRunner& Horse)
{
    if (Horse.GetWorld()->GetSubsystem<UPaddockFieldFeature>()) AddReplicatedComponent<UMudCoat>(Horse);
}
void UMudHoofprintsFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_Client || !World.GetSubsystem<UPaddockFieldFeature>() ||
        !APastureState::UsesBuiltInArena(World.GetMapName())) return;
    const FVector At(MudX, MudY, UPaddockFieldFeature::GroundZ(World, MudX, MudY) + 2.);
    World.SpawnActor<AMudPatch>(AMudPatch::StaticClass(), At, FRotator::ZeroRotator);
}
void UMudHoofprintsFeature::ResetField(UWorld& World)
{
    if (World.GetNetMode() == NM_Client) return;
    for (TActorIterator<AMudPatch> It(&World); It; ++It) It->ResetMud();
}
