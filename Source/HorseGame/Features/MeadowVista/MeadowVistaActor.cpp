#include "Features/MeadowVista/MeadowVistaActor.h"

#include "Components/BoxComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "ProceduralMeshComponent.h"

// ---------------------------------------------------------------------------------------------
// Inputs and shared helpers

TArray<MeadowVistaArt::FSolidBox> MeadowVistaArt::SolidBoxes(const vista::Place& At)
{
    TArray<FSolidBox> Boxes;
    for (const vista::Footprint& F : vista::farm(At).footprints)
        if (F.solid)
            Boxes.Add({FTransform(FRotator(0, F.yaw, 0), FVector(F.x, F.y, F.height / 2)), FVector(F.hx, F.hy, F.height / 2)});
    return Boxes;
}

FString MeadowVistaArt::MeshPath(vista::Kind Kind)
{
    static const TCHAR* Names[] = {TEXT("Stable"), TEXT("Fence"), TEXT("WindmillTower"), TEXT("Fan")};
    const TCHAR* Name = Names[uint8(Kind)];
    return FString::Printf(TEXT("/Game/Features/MeadowVista/SM_Vista_%s.SM_Vista_%s"), Name, Name);
}

double MeadowVistaArt::HourFrom(const TCHAR* CommandLine)
{
    float Hour = 16;
    FParse::Value(CommandLine, TEXT("MeadowHour="), Hour);
    return FMath::Clamp(double(Hour), 13.0, 18.0);
}

vista::Wind MeadowVistaArt::WindFrom(const TCHAR* CommandLine)
{
    vista::Wind Wind;
    float Strength = float(Wind.strength), Yaw = float(Wind.heading);
    FParse::Value(CommandLine, TEXT("MeadowWind="), Strength);
    FParse::Value(CommandLine, TEXT("MeadowWindYaw="), Yaw);
    Wind.strength = FMath::Clamp(double(Strength), 0.0, 1.0);
    Wind.heading = Yaw;
    return Wind;
}

vista::Place MeadowVistaArt::PlaceFrom(const TCHAR* CommandLine)
{
    vista::Place At;
    FString Text;
    if (FParse::Value(CommandLine, TEXT("FarmAt="), Text, false))
    {
        TArray<FString> Parts;
        Text.ParseIntoArray(Parts, TEXT(","));
        if (Parts.Num() == 3)
            At = {FCString::Atod(*Parts[0]), FCString::Atod(*Parts[1]), FCString::Atod(*Parts[2])};
    }
    return At;
}

int32 MeadowVistaArt::ActiveSuns(const UWorld* World)
{
    int32 Count = 0;
    for (TActorIterator<AActor> It(const_cast<UWorld*>(World)); It; ++It)
    {
        TInlineComponentArray<UDirectionalLightComponent*> Lights(*It);
        for (const UDirectionalLightComponent* Light : Lights)
            Count += Light->IsRegistered() && Light->IsVisible() && Light->bAffectsWorld;
    }
    return Count;
}

namespace
{
UMaterialInterface* VistaPaint()
{
    // Pine Valley's matte vertex-colour material, with an engine fallback.
    UMaterialInterface* Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Features/PineValley/Paint.Paint"), nullptr, LOAD_NoWarn | LOAD_Quiet);
    return Paint ? Paint : LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"));
}

UStaticMeshComponent* VistaPart(AActor& Owner, USceneComponent* Parent, UStaticMesh* Mesh, const FTransform& Relative, const FLinearColor* Tint)
{
    auto* Part = NewObject<UStaticMeshComponent>(&Owner);
    Part->SetupAttachment(Parent);
    Part->SetStaticMesh(Mesh);
    Part->SetRelativeTransform(Relative);
    // Visuals never block; the solid boxes do.
    Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    if (Tint)
    {
        UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
        if (auto* Mid = UMaterialInstanceDynamic::Create(Base, &Owner))
        {
            Mid->SetVectorParameterValue(TEXT("Color"), *Tint);
            Part->SetMaterial(0, Mid);
        }
    }
    Part->RegisterComponent();
    return Part;
}
} // namespace

// ---------------------------------------------------------------------------------------------
// Light

AMeadowLight::AMeadowLight()
{
    bReplicates = false;
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickInterval = 0.25f;
}

void AMeadowLight::BeginPlay()
{
    Super::BeginPlay();
    const TCHAR* CommandLine = FCommandLine::Get();
    Preset = vista::afternoon(MeadowVistaArt::HourFrom(CommandLine), MeadowVistaArt::WindFrom(CommandLine));
    UWorld& World = *GetWorld();
    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transient;
    // Add only what the map does not already have.
    if (!TActorIterator<ASkyLight>(&World))
    {
        // A sky atmosphere gives the sky light something to capture and the distance its haze.
        bool bAtmosphere = false;
        for (TActorIterator<AActor> It(&World); It && !bAtmosphere; ++It)
            bAtmosphere = It->FindComponentByClass<USkyAtmosphereComponent>() != nullptr;
        if (!bAtmosphere)
            if ((Sky = World.SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params)))
            {
                auto* Atmosphere = NewObject<USkyAtmosphereComponent>(Sky);
                Sky->SetRootComponent(Atmosphere);
                // A brighter, bluer sky lifts the captured fill so shade reads cool instead of black.
                Atmosphere->SkyLuminanceFactor = FLinearColor(1.5f, 1.65f, 1.9f);
                // The backdrop is only 75 to 190 m out. Scale the air so it hazes like a few
                // kilometres and the far ridge turns pale and cool, while the arena stays clear.
                Atmosphere->AerialPespectiveViewDistanceScale = 40.f;
                Atmosphere->AerialPerspectiveStartDepth = 0.04f;
                Atmosphere->RegisterComponent();
            }
        // Native components register while the actor spawns, so settings go through the setters,
        // which mark the render state dirty, rather than raw field writes.
        if (auto* Fill = World.SpawnActor<ASkyLight>(ASkyLight::StaticClass(), FTransform::Identity, Params))
        {
            USkyLightComponent* Light = Fill->GetLightComponent();
            Light->SetMobility(EComponentMobility::Movable);
            Light->bRealTimeCapture = false; // The default; picked up by the setters below.
            Light->SetIntensity(Preset.skyIntensity);
            // Warm grass bounce from below, so bellies and shaded flanks keep some colour.
            Light->SetLowerHemisphereColor(FLinearColor(0.26f, 0.27f, 0.17f));
        }
    }
    if (!TActorIterator<AExponentialHeightFog>(&World))
        if (auto* Fog = World.SpawnActor<AExponentialHeightFog>(AExponentialHeightFog::StaticClass(), FTransform::Identity, Params))
        {
            UExponentialHeightFogComponent* Haze = Fog->GetComponent();
            Haze->SetFogDensity(Preset.fogDensity);
            Haze->SetFogHeightFalloff(Preset.fogFalloff);
            // The fog paints the horizon sky and the distant air one clear blue. The bare
            // atmosphere alone reads grey-green at this fixed exposure.
            Haze->SetFogInscatteringColor(FLinearColor(0.6f, 0.98f, 1.8f));
            // Clear around the riders; a warm glow gathers only close around the low sun.
            Haze->SetStartDistance(2500.f);
            Haze->SetDirectionalInscatteringExponent(12.f);
            Haze->SetDirectionalInscatteringColor(FLinearColor(0.9f, 0.62f, 0.34f));
        }
    // The world sorts volumes by priority when they register, which happens during the spawn itself,
    // so after Priority is set the volume is removed and inserted again to take its sorted place.
    if (auto* Volume = World.SpawnActor<APostProcessVolume>(APostProcessVolume::StaticClass(), FTransform::Identity, Params))
    {
        // Locked exposure: the histogram's minimum and maximum are the same EV100, with no extra bias.
        Volume->bUnbound = true;
        Volume->Priority = 10;
        FPostProcessSettings& S = Volume->Settings;
        S.bOverride_AutoExposureMinBrightness = S.bOverride_AutoExposureMaxBrightness = true;
        S.AutoExposureMinBrightness = S.AutoExposureMaxBrightness = float(Preset.exposureEV100);
        S.bOverride_AutoExposureBias = true;
        S.AutoExposureBias = 0.f;
        S.bOverride_BloomIntensity = true;
        S.BloomIntensity = float(Preset.bloom);
        // Open the toe and lift the darks toward blue, so shaded sides read instead of crushing.
        S.bOverride_FilmToe = true;
        S.FilmToe = 0.45f;
        S.bOverride_ColorGammaShadows = true;
        S.ColorGammaShadows = FVector4(1.04f, 1.07f, 1.14f, 1.f);
        World.RemovePostProcessVolume(Volume);
        World.AddPostProcessVolume(Volume);
    }
}

void AMeadowLight::Apply(UDirectionalLightComponent& Sun) const
{
    Applied = &Sun;
    Sun.SetMobility(EComponentMobility::Movable);
    Sun.SetWorldRotation(FRotator(Preset.sunPitch, Preset.sunYaw, 0));
    Sun.SetIntensity(float(Preset.lux));
    Sun.SetUseTemperature(true);
    Sun.SetTemperature(float(Preset.kelvin));
    Sun.SetAtmosphereSunLight(true);
    Sun.SetDynamicShadowDistanceMovableLight(6000);
}

void AMeadowLight::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    Waited += DeltaSeconds;
    // The arena's sun belongs to the game state, which reaches a client after this actor begins
    // play. Prefer any sun that is not ours; add one only if none has appeared after two seconds.
    UDirectionalLightComponent* Theirs = nullptr;
    for (TActorIterator<AActor> It(GetWorld()); It && !Theirs; ++It)
    {
        if (*It == OwnSun)
            continue;
        TInlineComponentArray<UDirectionalLightComponent*> Lights(*It);
        for (UDirectionalLightComponent* Light : Lights)
            if (Light->IsVisible() && Light->bAffectsWorld)
            {
                Theirs = Light;
                break;
            }
    }
    if (Theirs)
    {
        if (OwnSun)
        {
            OwnSun->Destroy();
            OwnSun = nullptr;
        }
        Apply(*Theirs);
    }
    else if (!OwnSun && Waited > 2)
    {
        FActorSpawnParameters Params;
        Params.ObjectFlags |= RF_Transient;
        if (auto* Sun = GetWorld()->SpawnActor<ADirectionalLight>(ADirectionalLight::StaticClass(), FTransform::Identity, Params))
        {
            OwnSun = Sun;
            Apply(*CastChecked<UDirectionalLightComponent>(Sun->GetLightComponent()));
            // The sky was captured before this sun existed; capture it again with the sun in place.
            if (bRecaptured)
                RecaptureSky();
        }
    }
    else if (OwnSun)
        Apply(*CastChecked<UDirectionalLightComponent>(CastChecked<ADirectionalLight>(OwnSun)->GetLightComponent()));
    // Capture the sky once the sun and atmosphere are in place.
    if (!bRecaptured && Waited > 1)
    {
        bRecaptured = true;
        RecaptureSky();
    }
    // The sun is fixed for the session; keep checking only while the game state may still arrive.
    if (Waited > 10)
        SetActorTickEnabled(false);
}

void AMeadowLight::SetPreset(const vista::Light& Light)
{
    Preset = Light;
    if (UDirectionalLightComponent* Sun = Applied.Get())
        Apply(*Sun);
}

void AMeadowLight::RecaptureSky()
{
    for (TActorIterator<ASkyLight> It(GetWorld()); It; ++It)
        It->GetLightComponent()->RecaptureSky();
}

void UMeadowLightFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() != NM_DedicatedServer)
        World.SpawnActor<AMeadowLight>();
}

// ---------------------------------------------------------------------------------------------
// Backdrop

AMeadowBackdrop::AMeadowBackdrop()
{
    bReplicates = false;
    Ridge = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Ridge"));
    SetRootComponent(Ridge);
    Ridge->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Ridge->SetCastShadow(false);
}

namespace
{
std::function<double(double, double, double)>& VistaSnowLine()
{
    static std::function<double(double, double, double)> Line;
    return Line;
}
} // namespace

void MeadowVistaArt::SetSnowLine(UWorld* World, std::function<double(double X, double Y, double Height)> Line)
{
    VistaSnowLine() = MoveTemp(Line);
    if (World)
        for (TActorIterator<AMeadowBackdrop> It(World); It; ++It)
            It->Rebuild();
}

void AMeadowBackdrop::BeginPlay()
{
    Super::BeginPlay();
    Rebuild();
}

void AMeadowBackdrop::Rebuild()
{
    const double Hour = MeadowVistaArt::HourFrom(FCommandLine::Get());
    const std::vector<vista::Tri> Tris = vista::backdrop(69, vista::afternoon(Hour).sunAzimuth, VistaSnowLine());
    Ridge->ClearAllMeshSections();
    TArray<FVector> Vertices, Normals;
    TArray<int32> Triangles;
    TArray<FColor> Colours;
    for (const vista::Tri& T : Tris)
    {
        const FVector P0(T.p[0][0], T.p[0][1], T.p[0][2]), P1(T.p[1][0], T.p[1][1], T.p[1][2]), P2(T.p[2][0], T.p[2][1], T.p[2][2]);
        FVector Face = FVector::CrossProduct(P1 - P2, P0 - P2).GetSafeNormal();
        if (T.soften > 0)
        {
            // Lean toward the sky and the arena: distant faces flatten like air-softened ridges.
            const FVector Centre = (P0 + P1 + P2) / 3;
            const FVector Calm = (FVector(-Centre.X, -Centre.Y, 0).GetSafeNormal() * 0.6 + FVector::UpVector * 0.8).GetSafeNormal();
            Face = FMath::Lerp(Face, Calm, float(T.soften)).GetSafeNormal();
        }
        for (const FVector& P : {P0, P1, P2})
        {
            Triangles.Add(Vertices.Num());
            Vertices.Add(P);
            Normals.Add(Face);
            Colours.Add(FColor(T.colour.r, T.colour.g, T.colour.b, 0));
        }
    }
    Ridge->CreateMeshSection(0, Vertices, Triangles, Normals, TArray<FVector2D>(), Colours, TArray<FProcMeshTangent>(), false);
    Ridge->SetMaterial(0, VistaPaint());
    UE_LOG(LogTemp, Display, TEXT("MeadowBackdrop: %d triangles beyond the walls, no collision"), Triangles.Num() / 3);
}

void UMeadowBackdropFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() != NM_DedicatedServer)
        World.SpawnActor<AMeadowBackdrop>();
}

// ---------------------------------------------------------------------------------------------
// Farm

AMeadowFarm::AMeadowFarm()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Origin")));
}

void AMeadowFarm::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(AMeadowFarm, PlaceX, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AMeadowFarm, PlaceY, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AMeadowFarm, PlaceYaw, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AMeadowFarm, WindStrength, COND_InitialOnly);
}

AMeadowFarm* AMeadowFarm::Find(const UWorld* World)
{
    if (!World)
        return nullptr;
    TActorIterator<AMeadowFarm> It(const_cast<UWorld*>(World));
    return It ? *It : nullptr;
}

void AMeadowFarm::Configure(const vista::Place& At, const vista::Wind& InWind)
{
    PlaceX = At.x, PlaceY = At.y, PlaceYaw = At.yaw;
    WindStrength = float(InWind.strength);
}

void AMeadowFarm::BeginPlay()
{
    Super::BeginPlay();
    Build();
    // The server needs the solid boxes but not the turning fan.
    SetActorTickEnabled(GetNetMode() != NM_DedicatedServer);
}

void AMeadowFarm::Build()
{
    const vista::Place At = Placement();
    if (const std::string Error = vista::validatePlace(At); !Error.empty())
    {
        UE_LOG(LogTemp, Error, TEXT("MeadowFarm refused at %.0f,%.0f: %s"), At.x, At.y, UTF8_TO_TCHAR(Error.c_str()));
        return;
    }
    USceneComponent* Root = GetRootComponent();
    // Solid parts: simple boxes that match the visible edges, identical on every peer.
    int32 Solid = 0;
    for (const MeadowVistaArt::FSolidBox& Box : MeadowVistaArt::SolidBoxes(At))
    {
        auto* Shape = NewObject<UBoxComponent>(this);
        Shape->SetupAttachment(Root);
        Shape->SetBoxExtent(Box.Extent, false);
        Shape->SetRelativeTransform(Box.Transform);
        Shape->SetCollisionProfileName(TEXT("BlockAll"));
        Shape->RegisterComponent();
        ++Solid;
    }
    // A dedicated server needs only the solid boxes. Clients build visuals even without rendering
    // (-nullrhi), because the probe reads the fan pivot there.
    if (GetNetMode() == NM_DedicatedServer)
    {
        bBuilt = true;
        UE_LOG(LogTemp, Display, TEXT("MeadowFarm at %.0f,%.0f yaw %.0f: %d solid boxes, no visuals on the dedicated server"), At.x, At.y, At.yaw, Solid);
        return;
    }
    // Visuals: the imported pieces, or tinted engine shapes until Tools/MeadowVista/import_vista.py has run.
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    UStaticMesh* Cylinder = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
    const FLinearColor Cream(0.8f, 0.62f, 0.4f), Red(0.45f, 0.04f, 0.02f), Wood(0.15f, 0.08f, 0.04f), Sail(0.85f, 0.78f, 0.62f);
    bool bImported = true;
    for (const vista::Piece& P : vista::farm(At).pieces)
    {
        const FTransform Where(FRotator(0, P.yaw, 0), FVector(P.x, P.y, P.z));
        USceneComponent* Parent = Root;
        FTransform Local = Where;
        if (P.kind == vista::Kind::WindmillFan)
        {
            FanPivot = NewObject<USceneComponent>(this, TEXT("FanPivot"));
            FanPivot->SetupAttachment(Root);
            FanPivot->SetRelativeTransform(Where);
            FanPivot->RegisterComponent();
            Parent = FanPivot;
            Local = FTransform::Identity;
        }
        if (UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *MeadowVistaArt::MeshPath(P.kind), nullptr, LOAD_NoWarn | LOAD_Quiet))
        {
            UStaticMeshComponent* Part = VistaPart(*this, Parent, Mesh, Local, nullptr);
            Part->SetMaterial(0, VistaPaint());
            continue;
        }
        bImported = false;
        // Engine shapes are 100 cm across, centred; cylinders stand along Z.
        auto Shape = [&](UStaticMesh* Mesh, FVector Offset, FVector Size, const FLinearColor& Tint, FRotator Turn = FRotator::ZeroRotator) {
            VistaPart(*this, Parent, Mesh, FTransform(Turn, Offset, Size / 100) * Local, &Tint);
        };
        switch (P.kind)
        {
        case vista::Kind::Stable:
            Shape(Cube, {0, 0, vista::kStableWall / 2}, {2 * vista::kStableHalfX, 2 * vista::kStableHalfY, vista::kStableWall}, Cream);
            Shape(Cube, {0, 0, vista::kStableWall + 60}, {2 * vista::kStableHalfX + 80, 2 * vista::kStableHalfY + 40, 120}, Red);
            Shape(Cube, {0, 0, vista::kStableRidge - 60}, {2 * vista::kStableHalfX + 80, 200, 120}, Red);
            break;
        case vista::Kind::Fence:
            for (const double Z : {50.0, 98.0})
                Shape(Cube, {0, 0, Z}, {vista::kFenceLength, 10, 12}, Wood);
            for (const double X : {-142.0, 142.0})
                Shape(Cube, {X, 0, vista::kFenceHeight / 2}, {16, 16, vista::kFenceHeight}, Wood);
            break;
        case vista::Kind::WindmillTower:
            for (int32 I = 0; I < 4; ++I)
                Shape(Cylinder, {(I & 1 ? 1 : -1) * (vista::kTowerHalf - vista::kLegHalf), (I & 2 ? 1 : -1) * (vista::kTowerHalf - vista::kLegHalf),
                                 vista::kTowerHeight / 2},
                      {2 * vista::kLegHalf, 2 * vista::kLegHalf, vista::kTowerHeight}, Wood);
            Shape(Cube, {0, 0, vista::kTowerHeight}, {130, 130, 20}, Wood);
            break;
        case vista::Kind::WindmillFan:
            for (const double Roll : {0.0, 45.0, 90.0, 135.0})
                Shape(Cube, FVector::ZeroVector, {4, 2 * vista::kFanRadius, 40}, Sail, FRotator(0, 0, Roll));
            break;
        }
    }
    bBuilt = true;
    UE_LOG(LogTemp, Display, TEXT("MeadowFarm at %.0f,%.0f yaw %.0f: %d solid boxes, meshes %s, on %s"), At.x, At.y, At.yaw, Solid,
           bImported ? TEXT("imported") : TEXT("missing, using engine shapes"), GetNetMode() == NM_Client ? TEXT("client") : TEXT("server"));
}

double AMeadowFarm::FanDegrees() const
{
    if (!FanPivot)
        return 0;
    const double Roll = FanPivot->GetRelativeRotation().Roll;
    return Roll < 0 ? Roll + 360 : Roll;
}

void AMeadowFarm::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    const AGameStateBase* State = GetWorld()->GetGameState();
    if (!FanPivot || !State)
        return;
    // Server time, so a late joiner sees the same blade angle without any transform traffic.
    const vista::Place At = Placement();
    FanServerTime = State->GetServerWorldTimeSeconds();
    FanPivot->SetRelativeRotation(FRotator(0, At.yaw, vista::fanDegrees(FanServerTime, WindInput())));
}

void UMeadowFarmFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_Client)
        return;
    const TCHAR* CommandLine = FCommandLine::Get();
    vista::Place At = MeadowVistaArt::PlaceFrom(CommandLine);
    if (const std::string Error = vista::validatePlace(At); !Error.empty())
    {
        UE_LOG(LogTemp, Warning, TEXT("MeadowFarm: -FarmAt refused (%s); using the default placement"), UTF8_TO_TCHAR(Error.c_str()));
        At = vista::Place();
    }
    FActorSpawnParameters Params;
    Params.bDeferConstruction = true;
    auto* Farm = World.SpawnActor<AMeadowFarm>(AMeadowFarm::StaticClass(), FTransform::Identity, Params);
    if (!Farm)
        return;
    Farm->Configure(At, MeadowVistaArt::WindFrom(CommandLine));
    Farm->FinishSpawning(FTransform::Identity);
}
