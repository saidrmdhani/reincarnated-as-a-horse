#include "Features/Upheaval/UpheavalActor.h"

#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/PlanetGround/PlanetGroundActor.h"
#include "Features/StreamFord/StreamFordActor.h"
#include "Features/Watercourse/WatercourseActor.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "ProceduralMeshComponent.h"
#include "TimerManager.h"

UpheavalArt::FRequest UpheavalArt::FromCommandLine(const TCHAR* CommandLine)
{
    FRequest Out;
    FString List;
    FParse::Value(CommandLine, TEXT("PastureFeatures="), List, false);
    // The probe drills by default: a slide on its stand point, two steps a second.
    if (UPastureFeature::IsListed(List, TEXT("UpheavalProbe")))
        Out.Script = TEXT("Drill"), Out.Rate = 0.5f;
    FParse::Value(CommandLine, TEXT("UpheavalScript="), Out.Script);
    FParse::Value(CommandLine, TEXT("UpheavalRate="), Out.Rate);
    FParse::Value(CommandLine, TEXT("UpheavalStart="), Out.Start);
    Out.bPersist = FParse::Param(CommandLine, TEXT("UpheavalPersist"));
    Out.Rate = FMath::Clamp(Out.Rate, 0.f, 60.f);
    Out.Start = FMath::Clamp(Out.Start, 0, 100000);
    return Out;
}

FColor UpheavalArt::ColourOf(upheaval::Material SurfaceMaterial, double Cooling, double Shade)
{
    using upheaval::Material;
    uint32 Hex = 0x6E6A64;
    switch (SurfaceMaterial)
    {
    case Material::None: Hex = 0x6C9A3E; break;
    case Material::Scarp: Hex = 0x7A746B; break;    // Fresh slate-grey rock, lighter than basalt.
    case Material::Fissure: Hex = 0x2A2522; break;
    case Material::Debris: Hex = 0x7D6A55; break;   // Broken soil and stone.
    case Material::Rockfall: Hex = 0x5F5B56; break;
    case Material::Runout: Hex = 0xE4ECF0; break;   // Packed snow, a touch blue in shade.
    case Material::Ash: Hex = 0x8A8784; break;
    case Material::Pumice: Hex = 0xC9C2B2; break;
    case Material::Clinker: Hex = 0x4A3B33; break;
    case Material::Basalt: Hex = 0x2E2F35; break;
    case Material::LavaDome: Hex = 0x3A3036; break;
    case Material::Crust: Hex = 0x2E2F35; break;
    case Material::Geothermal: Hex = 0x4FA7A3; break; // A mineral pool.
    case Material::Sinter: Hex = 0xD8CDA6; break;
    }
    double R = double((Hex >> 16) & 255), G = double((Hex >> 8) & 255), B = double(Hex & 255);
    if (SurfaceMaterial == Material::Crust || SurfaceMaterial == Material::LavaDome)
    {
        // Glowing orange, then a dark red crust, then basalt.
        const double Hot = FMath::Clamp((Cooling - 0.55) / 0.45, 0.0, 1.0), Warm = FMath::Clamp(Cooling / 0.55, 0.0, 1.0);
        R = FMath::Lerp(FMath::Lerp(R, 92.0, Warm), 255.0, Hot);
        G = FMath::Lerp(FMath::Lerp(G, 42.0, Warm), 118.0, Hot);
        B = FMath::Lerp(FMath::Lerp(B, 30.0, Warm), 36.0, Hot);
    }
    R *= Shade, G *= Shade, B *= Shade;
    const genfield::Rgb C = genfield::detail::paint(R, G, B);
    return FColor(C.r, C.g, C.b, 0);
}

FLinearColor UpheavalArt::BurstColour(upheaval::Burst::Kind Kind)
{
    switch (Kind)
    {
    case upheaval::Burst::AshColumn: return FLinearColor(0.16f, 0.15f, 0.15f);
    case upheaval::Burst::Glow: return FLinearColor(1.0f, 0.36f, 0.06f);
    case upheaval::Burst::Steam: return FLinearColor(0.85f, 0.87f, 0.88f);
    case upheaval::Burst::SnowCloud: return FLinearColor(0.92f, 0.95f, 0.98f);
    case upheaval::Burst::Dust: return FLinearColor(0.42f, 0.35f, 0.27f);
    }
    return FLinearColor::Gray;
}

namespace
{
void UpheavalTri(const FVector& A, const FVector& B, const FVector& C, FColor Colour, TArray<FVector>& V, TArray<int32>& T, TArray<FVector>& N,
                 TArray<FColor>& Cs)
{
    // Unreal's front face: (B - C) x (A - C) points out.
    FVector Normal = FVector::CrossProduct(B - C, A - C).GetSafeNormal();
    const int32 Base = V.Num();
    V.Append({A, B, C});
    N.Append({Normal, Normal, Normal});
    Cs.Append({Colour, Colour, Colour});
    T.Append({Base, Base + 1, Base + 2});
}

// A prism with `Sides` sides between two rings, capped; Top may be smaller (a cone) and tilted.
void UpheavalPrism(const FTransform& At, int32 Sides, double Radius, double TopRadius, double Height, double TopTilt, FColor Side, FColor Top,
                   TArray<FVector>& V, TArray<int32>& T, TArray<FVector>& N, TArray<FColor>& Cs)
{
    TArray<FVector> Low, High;
    for (int32 K = 0; K < Sides; ++K)
    {
        const double A = 2 * PI * K / Sides;
        Low.Add(At.TransformPosition(FVector(Radius * FMath::Cos(A), Radius * FMath::Sin(A), 0)));
        High.Add(At.TransformPosition(FVector(TopRadius * FMath::Cos(A), TopRadius * FMath::Sin(A), Height + TopTilt * FMath::Cos(A))));
    }
    const FVector Centre = At.TransformPosition(FVector(0, 0, Height));
    for (int32 K = 0; K < Sides; ++K)
    {
        const int32 J = (K + 1) % Sides;
        UpheavalTri(Low[K], High[K], Low[J], Side, V, T, N, Cs);
        UpheavalTri(Low[J], High[K], High[J], Side, V, T, N, Cs);
        if (TopRadius > 0)
            UpheavalTri(High[K], Centre, High[J], Top, V, T, N, Cs);
    }
}

// A faceted box: eight corners nudged by the prop's id, so no two boulders match.
void UpheavalBoulder(const upheaval::Prop& P, FColor Colour, TArray<FVector>& V, TArray<int32>& T, TArray<FVector>& N, TArray<FColor>& Cs)
{
    const FTransform At(FRotator(P.tilt, P.yaw, P.tilt * 0.5), FVector(P.x, P.y, P.z - P.height * 0.15));
    FVector C[8];
    for (int32 K = 0; K < 8; ++K)
    {
        const double J = upheaval::detail::unitOf(P.id, uint64(K)) * 0.3 + 0.85;
        const double X = (K & 1 ? 0.5 : -0.5) * P.width * J, Y = (K & 2 ? 0.5 : -0.5) * P.depth * J, Z = (K & 4 ? P.height * (0.9 + 0.2 * J) : 0);
        C[K] = At.TransformPosition(FVector(X * (K & 4 ? 0.75 : 1), Y * (K & 4 ? 0.8 : 1), Z));
    }
    const int32 Faces[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
    for (const auto& F : Faces)
    {
        UpheavalTri(C[F[0]], C[F[1]], C[F[2]], Colour, V, T, N, Cs);
        UpheavalTri(C[F[0]], C[F[2]], C[F[3]], Colour, V, T, N, Cs);
    }
}
} // namespace

void UpheavalArt::AddProp(const upheaval::Prop& P, FColor Colour, TArray<FVector>& V, TArray<int32>& T, TArray<FVector>& N, TArray<FColor>& Cs)
{
    switch (P.shape)
    {
    case upheaval::Prop::Column:
    {
        // Hexagonal, its top cut at a slant and a shade lighter.
        const FTransform At(FRotator(0, P.yaw, 0), FVector(P.x, P.y, P.z - 10));
        const FColor Top(FMath::Min(255, Colour.R + 14), FMath::Min(255, Colour.G + 14), FMath::Min(255, Colour.B + 16), 0);
        UpheavalPrism(At, 6, P.width * 0.5, P.width * 0.5, P.height + 10, 6, Colour, Top, V, T, N, Cs);
        break;
    }
    case upheaval::Prop::Trunk:
    {
        // A snapped trunk leaning downslope, a pale broken top.
        const FTransform At(FRotator(-P.tilt, P.yaw, 0), FVector(P.x, P.y, P.z - 20));
        const genfield::Rgb Bark = genfield::detail::paint(92, 64, 44), Wood = genfield::detail::paint(205, 178, 128);
        UpheavalPrism(At, 6, P.width * 0.5, P.width * 0.4, P.height + 20, 9, FColor(Bark.r, Bark.g, Bark.b, 0), FColor(Wood.r, Wood.g, Wood.b, 0), V, T, N,
                      Cs);
        break;
    }
    case upheaval::Prop::Vent:
    {
        const FTransform At(FRotator(0, P.yaw, 0), FVector(P.x, P.y, P.z - 5));
        UpheavalPrism(At, 6, P.width * 0.5, P.width * 0.22, P.height + 5, 0, Colour, FColor(40, 34, 30, 0), V, T, N, Cs);
        break;
    }
    default:
        UpheavalBoulder(P, Colour, V, T, N, Cs);
        break;
    }
}

FTransform UpheavalArt::SolidTransform(const upheaval::Prop& P, FVector& OutExtent)
{
    if (P.shape == upheaval::Prop::Trunk)
    {
        // The trunk leans along its yaw (AddProp): the box covers its reach and its lowered top.
        // Exact math: every peer places the same box.
        const double Tilt = P.tilt * upheaval::detail::kDegrees;
        const double Reach = P.height * upheaval::detail::dm::sin(Tilt);
        OutExtent = FVector((Reach + P.width) * 0.5, P.width * 0.5, P.height * upheaval::detail::dm::cos(Tilt) * 0.5);
        const FRotator Yaw(0, P.yaw, 0);
        return FTransform(Yaw, FVector(P.x, P.y, P.z) + Yaw.Vector() * Reach * 0.5 + FVector(0, 0, OutExtent.Z));
    }
    // Columns are thinner than their footprint suggests; boulders sit a little sunk.
    const double Scale = P.shape == upheaval::Prop::Column ? 0.45 : 0.42;
    OutExtent = FVector(P.width * Scale, P.depth * Scale, P.height * 0.5);
    return FTransform(FRotator(0, P.yaw, 0), FVector(P.x, P.y, P.z + OutExtent.Z));
}

FString UpheavalArt::JournalPath(const FString& Script, const genfield::Field& Field)
{
    return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Upheaval"),
                           FString::Printf(TEXT("Upheaval-v%u-%s-%llu-%dx%d.txt"), upheaval::kVersion, *Script, static_cast<unsigned long long>(Field.seed),
                                           Field.layout.patchesX, Field.layout.patchesY));
}

FUpheavalEventEntry FUpheavalEventEntry::From(const upheaval::Event& E)
{
    FUpheavalEventEntry Out;
    Out.Kind = uint8(E.kind), Out.Step = E.step, Out.Cue = E.cue, Out.X = E.x, Out.Y = E.y, Out.Heading = E.heading, Out.Size = E.size;
    Out.Magnitude = E.magnitude, Out.Flags = E.flags, Out.Salt = E.salt;
    return Out;
}

upheaval::Event FUpheavalEventEntry::ToEvent() const
{
    upheaval::Event E;
    E.kind = upheaval::Kind(FMath::Min<uint8>(Kind, uint8(upheaval::kKinds - 1)));
    E.step = Step, E.cue = Cue, E.x = X, E.y = Y, E.heading = Heading, E.size = Size, E.magnitude = Magnitude, E.flags = Flags, E.salt = Salt;
    return E;
}

// ---------------------------------------------------------------------------------------------

AUpheavalLog::AUpheavalLog()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickInterval = 0.05f;
    // Static, so the solids under it can be static.
    USceneComponent* Origin = CreateDefaultSubobject<USceneComponent>(TEXT("Origin"));
    Origin->SetMobility(EComponentMobility::Static);
    SetRootComponent(Origin);
}

void AUpheavalLog::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AUpheavalLog, Events);
    DOREPLIFETIME(AUpheavalLog, Clock);
    DOREPLIFETIME(AUpheavalLog, Rate);
}

AUpheavalLog* AUpheavalLog::Find(const UWorld* World)
{
    if (!World)
        return nullptr;
    TActorIterator<AUpheavalLog> It(const_cast<UWorld*>(World));
    return It ? *It : nullptr;
}

void AUpheavalLog::Configure(const UpheavalArt::FRequest& InRequest)
{
    Request = InRequest;
    Rate = InRequest.Rate;
}

upheaval::Log AUpheavalLog::GetLog() const
{
    upheaval::Log Out;
    for (const FUpheavalEventEntry& E : Events)
        Out.events.push_back(E.ToEvent());
    return Out;
}

FString AUpheavalLog::Append(const upheaval::Event& Event, const genfield::Layout& Layout)
{
    if (!HasAuthority())
        return TEXT("only the server writes the log");
    upheaval::Log Current = GetLog();
    if (const std::string Why = upheaval::append(Current, Event, Layout, Clock.Step); !Why.empty())
        return UTF8_TO_TCHAR(Why.c_str());
    Events.Add(FUpheavalEventEntry::From(Event));
    Clock.LogDigest = upheaval::digest(Current);
    return FString();
}

void AUpheavalLog::Publish(int32 Applied, uint64 Checksum, uint64 Props)
{
    Clock.Applied = Applied;
    Clock.FieldChecksum = Checksum;
    Clock.PropDigest = Props;
}

void AUpheavalLog::Restore(const upheaval::Log& Loaded, int32 InStep)
{
    Events.Reset();
    for (const upheaval::Event& E : Loaded.events)
        Events.Add(FUpheavalEventEntry::From(E));
    Clock.Step = InStep;
    MarkPlanned();
}

void AUpheavalLog::BeginPlay()
{
    Super::BeginPlay();
    Hand();
}

void AUpheavalLog::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!HasAuthority() || Rate <= 0 || !Clock.bPlanned)
        return;
    // The clock runs only while someone rides, so nobody misses a cue by joining a moment late.
    const AGameStateBase* State = GetWorld()->GetGameState();
    if (!State || State->PlayerArray.Num() == 0)
        return;
    UUpheavalFeature* Feature = GetWorld()->GetSubsystem<UUpheavalFeature>();
    if (!Feature || !Feature->IsReady())
        return;
    Carry += DeltaSeconds;
    for (int32 K = 0; K < 4 && Carry >= Rate; ++K)
    {
        Carry -= Rate;
        ++Clock.Step;
        Feature->StepTo(Clock.Step);
        if (!Feature->IsReady())
            break; // An event landed: let the field rebuild before the clock moves on.
    }
    Carry = FMath::Min(Carry, Rate);
}

void AUpheavalLog::OnRep_Log() { Hand(); }

void AUpheavalLog::OnRep_Clock() { Hand(); }

void AUpheavalLog::Hand()
{
    if (!HasActorBegunPlay() && !HasAuthority())
        return; // BeginPlay hands everything once the initial properties are in.
    UUpheavalFeature* Feature = GetWorld() ? GetWorld()->GetSubsystem<UUpheavalFeature>() : nullptr;
    if (!Feature)
    {
        UE_LOG(LogTemp, Warning, TEXT("Upheaval log arrived, but this peer lacks -PastureFeatures=Upheaval"));
        return;
    }
    if (HasAuthority())
        return; // The server's feature owns the log directly.
    Feature->LogArrived(GetLog(), Clock);
}

void AUpheavalLog::BuildSolids(const upheaval::Terrain& Terrain)
{
    for (UBoxComponent* Old : Solids)
        if (Old)
        {
            // Free the deterministic name first: a rebuild reuses it before garbage collection runs.
            Old->Rename(nullptr, nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
            Old->DestroyComponent();
        }
    Solids.Reset();
    for (const upheaval::Prop& P : Terrain.solidsAndProps())
    {
        if (!P.solid)
            continue;
        FVector Extent;
        const FTransform At = UpheavalArt::SolidTransform(P, Extent);
        const FName Name(*FString::Printf(TEXT("Upheaval_%016llx"), static_cast<unsigned long long>(P.id)));
        auto* Box = NewObject<UBoxComponent>(this, Name);
        Box->SetBoxExtent(Extent, false);
        Box->SetMobility(EComponentMobility::Static);
        Box->SetCollisionProfileName(TEXT("BlockAll"));
        Box->SetGenerateOverlapEvents(false);
        Box->CanCharacterStepUpOn = ECB_No;
        Box->SetHiddenInGame(true);
        Box->SetWorldTransform(At);
        Box->SetupAttachment(GetRootComponent());
        Box->SetNetAddressable();
        Box->RegisterComponent();
        Solids.Add(Box);
    }
}

bool AUpheavalLog::IsSolid(const UPrimitiveComponent* Component) const
{
    for (const UBoxComponent* Box : Solids)
        if (Box == Component)
            return true;
    return false;
}

// ---------------------------------------------------------------------------------------------

UUpheavalRescue::UUpheavalRescue() { SetIsReplicatedByDefault(true); }

void UUpheavalRescue::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UUpheavalRescue, Rescues);
    DOREPLIFETIME(UUpheavalRescue, LastRefuge);
    DOREPLIFETIME(UUpheavalRescue, LastEvent);
}

void UUpheavalRescue::ServerRequestRescue_Implementation()
{
    AHorseRunner* Horse = Cast<AHorseRunner>(GetOwner());
    UUpheavalFeature* Feature = GetWorld() ? GetWorld()->GetSubsystem<UUpheavalFeature>() : nullptr;
    if (!Horse || !Feature)
        return;
    const double Now = GetWorld()->GetTimeSeconds();
    // One request every three seconds: repeating it cannot teleport a horse around the field.
    const FString Why = Now - LastRequest < 3 ? FString(TEXT("asked again too soon")) : Feature->RequestRescue(*Horse);
    LastRequest = Now;
    if (!Why.IsEmpty())
    {
        ++Refusals;
        LastRefusal = Why;
        ClientRescueRefused(Why);
    }
}

void UUpheavalRescue::ClientRescued_Implementation(FVector Location, int32 Event)
{
    if (AHorseRunner* Horse = Cast<AHorseRunner>(GetOwner()))
        Horse->TeleportTo(Location, Horse->GetActorRotation(), false, true);
    LastRefuge = Location;
    LastEvent = Event;
    UE_LOG(LogTemp, Display, TEXT("Upheaval: rescued to %s from event %d"), *Location.ToCompactString(), Event);
}

void UUpheavalRescue::ClientRescueRefused_Implementation(const FString& Why)
{
    // A listen server's own horse already counted it in ServerRequestRescue.
    if (!GetOwner() || !GetOwner()->HasAuthority())
        ++Refusals;
    LastRefusal = Why;
    UE_LOG(LogTemp, Display, TEXT("Upheaval: rescue refused: %s"), *Why);
}

void UUpheavalRescue::Rescue(const FVector& Location, int32 Event)
{
    AHorseRunner* Horse = Cast<AHorseRunner>(GetOwner());
    if (!Horse || !Horse->HasAuthority())
        return;
    Horse->TeleportTo(Location, Horse->GetActorRotation(), false, true);
    ++Rescues;
    LastRefuge = Location;
    LastEvent = Event;
    ClientRescued(Location, Event);
}

// ---------------------------------------------------------------------------------------------

AUpheavalArt::AUpheavalArt()
{
    PrimaryActorTick.bCanEverTick = true;
    Ground = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Skin"));
    SetRootComponent(Ground);
    Props = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Props"));
    Props->SetupAttachment(Ground);
    Water = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Water"));
    Water->SetupAttachment(Ground);
    for (UProceduralMeshComponent* Mesh : {Ground.Get(), Props.Get(), Water.Get()})
    {
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->bUseAsyncCooking = true;
    }
    Water->SetCastShadow(false);
    for (int32 K = 0; K < 5; ++K)
    {
        auto* Puff = CreateDefaultSubobject<UInstancedStaticMeshComponent>(*FString::Printf(TEXT("Puff%d"), K));
        Puff->SetupAttachment(Ground);
        Puff->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Puff->SetCastShadow(false);
        Puffs.Add(Puff);
    }
}

void AUpheavalArt::Build(std::shared_ptr<const upheaval::Terrain> Terrain, const genfield::Field& Field, int32 Step)
{
    Shown = MoveTemp(Terrain);
    FieldShown = Field;
    SkinKey = -1;
    Skin(Step);
    // Props: one section, Pine Valley's Paint.
    UMaterialInterface* Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Features/PineValley/Paint.Paint"));
    if (!Paint)
        Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"));
    TArray<FVector> V, N;
    TArray<int32> T;
    TArray<FColor> C;
    for (const upheaval::Prop& P : Shown->solidsAndProps())
    {
        const double Shade = 0.85 + 0.3 * upheaval::detail::unitOf(P.id, 9);
        UpheavalArt::AddProp(P, UpheavalArt::ColourOf(P.material == upheaval::Material::None ? upheaval::Material::Rockfall : P.material, 0, Shade), V, T, N, C);
    }
    Props->ClearAllMeshSections();
    if (V.Num())
    {
        Props->CreateMeshSection(0, V, T, N, TArray<FVector2D>(), C, TArray<FProcMeshTangent>(), false);
        if (Paint)
            Props->SetMaterial(0, Paint);
    }
    // Ponds and spills, as Watercourse draws its own water.
    Water->ClearAllMeshSections();
    UMaterialInterface* Surface = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Features/PineValley/Stream.Stream"));
    if (!Surface)
        Surface = Paint;
    struct FOwnWater
    {
        const upheaval::Terrain* T;
        stream::Water water(double X, double Y) const { return T->ownWater(X, Y); }
    } Source{Shown.get()};
    int32 Section = 0;
    for (const upheaval::Imprint& M : Shown->imprints())
    {
        if (!M.dam.found)
            continue;
        const genfield::Layout& L = Field.layout;
        const genfield::Region R{int64(FMath::FloorToDouble((M.minX - L.originX) / L.cell)), int64(FMath::FloorToDouble((M.minY - L.originY) / L.cell)),
                                 int64(FMath::CeilToDouble((M.maxX - L.originX) / L.cell)), int64(FMath::CeilToDouble((M.maxY - L.originY) / L.cell))};
        const std::vector<stream::WaterVertex> Sheet = stream::waterSheetOf(Source, L, R);
        if (Sheet.empty())
            continue;
        TArray<FVector> WV, WN;
        TArray<int32> WT;
        TArray<FColor> WC;
        StreamFordArt::ToSection(Sheet, WV, WT, WN, WC);
        Water->CreateMeshSection(Section, WV, WT, WN, TArray<FVector2D>(), WC, TArray<FProcMeshTangent>(), false);
        if (Surface)
            Water->SetMaterial(Section, Surface);
        ++Section;
    }
}

void AUpheavalArt::Skin(int32 Step)
{
    if (!Shown)
        return;
    // The lava's colour moves in eight bands as it cools; rebuild only when a band changes.
    uint64 Key = genfield::mix(Shown->imprints().size());
    for (const upheaval::Imprint& M : Shown->imprints())
        Key = genfield::mix(Key ^ uint64(FMath::RoundToInt(upheaval::cooling(M.e, Step) * 8)));
    if (Key == SkinKey)
        return;
    SkinKey = Key;
    UMaterialInterface* Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Features/PineValley/Paint.Paint"));
    if (!Paint)
        Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"));
    const genfield::Layout& L = FieldShown.layout;
    TArray<FVector> V, N;
    TArray<int32> T;
    TArray<FColor> C;
    const int64 NX = int64(L.patchesX) * genfield::cellsPerPatch(L), NY = int64(L.patchesY) * genfield::cellsPerPatch(L);
    TBitArray<> Done(false, int32(NX * NY));
    for (const upheaval::Imprint& M : Shown->imprints())
    {
        const int64 I0 = FMath::Max<int64>(0, int64(FMath::FloorToDouble((M.minX - L.originX) / L.cell)));
        const int64 J0 = FMath::Max<int64>(0, int64(FMath::FloorToDouble((M.minY - L.originY) / L.cell)));
        const int64 I1 = FMath::Min<int64>(NX, int64(FMath::CeilToDouble((M.maxX - L.originX) / L.cell)));
        const int64 J1 = FMath::Min<int64>(NY, int64(FMath::CeilToDouble((M.maxY - L.originY) / L.cell)));
        for (int64 J = J0; J < J1; ++J)
            for (int64 I = I0; I < I1; ++I)
            {
                if (Done[int32(J * NX + I)])
                    continue;
                Done[int32(J * NX + I)] = true;
                const double X0 = genfield::latticeX(L, I), Y0 = genfield::latticeY(L, J), X1 = genfield::latticeX(L, I + 1), Y1 = genfield::latticeY(L, J + 1);
                const upheaval::Point P = Shown->at((X0 + X1) / 2, (Y0 + Y1) / 2);
                if (P.material == upheaval::Material::None)
                    continue;
                const double Cooling = P.event >= 0 ? upheaval::cooling(Shown->imprints()[size_t(P.event)].e, Step) : 0;
                const double Shade = 0.9 + 0.2 * upheaval::detail::unitOf(uint64(P.event + 1) * 1315423911ull, uint64(I * 7919 + J));
                const FColor Colour = UpheavalArt::ColourOf(P.material, Cooling, Shade);
                // The ground's own corners, 3 cm up: the same facets, so nothing pokes through.
                const FVector A(X0, Y0, Shown->height(X0, Y0) + 3), B(X1, Y0, Shown->height(X1, Y0) + 3);
                const FVector D(X0, Y1, Shown->height(X0, Y1) + 3), E(X1, Y1, Shown->height(X1, Y1) + 3);
                if (genfield::risingDiagonal(I, J))
                {
                    UpheavalTri(A, E, B, Colour, V, T, N, C);
                    UpheavalTri(A, D, E, Colour, V, T, N, C);
                }
                else
                {
                    UpheavalTri(A, D, B, Colour, V, T, N, C);
                    UpheavalTri(B, D, E, Colour, V, T, N, C);
                }
            }
    }
    // Every triangle must face up under Unreal's winding.
    for (int32 K = 0; K + 2 < V.Num(); K += 3)
        if (N[K].Z < 0)
        {
            Swap(V[K + 1], V[K + 2]);
            N[K] = N[K + 1] = N[K + 2] = -N[K];
        }
    Ground->ClearAllMeshSections();
    if (V.Num())
    {
        Ground->CreateMeshSection(0, V, T, N, TArray<FVector2D>(), C, TArray<FProcMeshTangent>(), false);
        if (Paint)
            Ground->SetMaterial(0, Paint);
    }
}

void AUpheavalArt::SetStep(int32 Step, const upheaval::Log& Log)
{
    Skin(Step);
    // Cues for announced events, ongoing plumes for applied ones: both follow the clock alone.
    Looping.clear();
    for (size_t I = 0; I < Log.events.size(); ++I)
    {
        const upheaval::Event& E = Log.events[I];
        if (Step >= E.step - E.cue && Step < E.step)
        {
            const double Z = Shown ? Shown->height(E.x, E.y) : 0;
            for (const upheaval::Burst& B : upheaval::Terrain::cueOf(E, Z))
                Looping.push_back(B);
        }
    }
    if (Shown)
        for (const upheaval::Burst& B : Shown->ambient(Step))
            Looping.push_back(B);
}

void AUpheavalArt::Play(const std::vector<upheaval::Burst>& Bursts)
{
    for (const upheaval::Burst& B : Bursts)
        Live.Add({B, 0, false});
}

void AUpheavalArt::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    Clock += DeltaSeconds;
    if (!bPuffsLoaded)
    {
        bPuffsLoaded = true;
        UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Features/PineValley/Puff.Puff"), nullptr, LOAD_NoWarn | LOAD_Quiet);
        if (!Mesh)
            Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
        UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
        for (int32 K = 0; K < Puffs.Num(); ++K)
        {
            Puffs[K]->SetStaticMesh(Mesh);
            if (Base)
                if (UMaterialInstanceDynamic* Tint = UMaterialInstanceDynamic::Create(Base, this))
                {
                    Tint->SetVectorParameterValue(TEXT("Color"), UpheavalArt::BurstColour(upheaval::Burst::Kind(K)));
                    Puffs[K]->SetMaterial(0, Tint);
                }
        }
    }
    for (FLive& L : Live)
        L.Age += DeltaSeconds;
    Live.RemoveAll([](const FLive& L) { return L.Age > L.Burst.seconds; });
    TArray<TArray<FTransform>> Per;
    Per.SetNum(Puffs.Num());
    // A puff at phase T (0 to 1) of a burst: rising columns, spreading clouds, hovering glow.
    auto Emit = [&](const upheaval::Burst& B, double T, int32 Count) {
        for (int32 K = 0; K < Count; ++K)
        {
            const double U = upheaval::detail::unitOf(uint64(B.event + 7) * 2654435761ull, uint64(K));
            const double A = 2 * PI * (K + U) / Count;
            const double P = FMath::Clamp(T, 0.0, 1.0);
            const double Fade = P < 0.15 ? P / 0.15 : P > 0.7 ? (1 - P) / 0.3 : 1;
            double Spread = B.radius * (0.2 + 0.8 * P) * (0.4 + 0.6 * U), Rise = 0, Size = B.radius / 160 * (0.6 + P);
            switch (B.kind)
            {
            case upheaval::Burst::AshColumn: Rise = B.height * FMath::Pow(P, 0.7) * (0.35 + 0.65 * U); Spread *= 0.4 + P; break;
            case upheaval::Burst::Steam: Rise = B.height * P * (0.5 + 0.5 * U); Spread *= 0.5; Size *= 0.7; break;
            case upheaval::Burst::SnowCloud: Rise = B.height * 0.3 * P * U; Spread *= 1.4; Size *= 1.3; break;
            case upheaval::Burst::Dust: Rise = B.height * 0.5 * P * U; break;
            case upheaval::Burst::Glow: Rise = 15 + 25 * U; Spread *= 0.6; Size = 0.35 + 0.2 * U; break;
            }
            Per[int32(B.kind)].Add(FTransform(FRotator(0, A * 57.3, 0), FVector(B.x + Spread * FMath::Cos(A), B.y + Spread * FMath::Sin(A), B.z + Rise),
                                              FVector(FMath::Max(0.01, Size * Fade))));
        }
    };
    for (const FLive& L : Live)
        Emit(L.Burst, L.Age / L.Burst.seconds, L.Burst.kind == upheaval::Burst::AshColumn ? 28 : 18);
    for (size_t I = 0; I < Looping.size(); ++I)
    {
        // Loops run as staggered copies, so a plume never blinks out.
        const upheaval::Burst& B = Looping[I];
        for (int32 Copy = 0; Copy < 3; ++Copy)
            Emit(B, FMath::Fmod(Clock / B.seconds + Copy / 3.0 + I * 0.17, 1.0), 6);
    }
    for (int32 K = 0; K < Puffs.Num(); ++K)
    {
        UInstancedStaticMeshComponent* Puff = Puffs[K];
        if (Per[K].Num() == 0)
        {
            // Idle: touch nothing, so a still sky costs no render-state updates.
            if (Puff->GetInstanceCount())
                Puff->ClearInstances();
            continue;
        }
        if (Puff->GetInstanceCount() == Per[K].Num())
            Puff->BatchUpdateInstancesTransforms(0, Per[K], true, true);
        else
        {
            Puff->ClearInstances();
            Puff->AddInstances(Per[K], false, true);
        }
    }
}

// ---------------------------------------------------------------------------------------------

void UUpheavalFeature::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    FString List;
    FParse::Value(FCommandLine::Get(), TEXT("PastureFeatures="), List, false);
    // Upheaval wraps whatever ground the field has, so the ground slices go first.
    if (IsListed(List, TEXT("Watercourse")))
        Water = Collection.InitializeDependency<UWatercourseFeature>();
    if (IsListed(List, TEXT("PlanetGround")))
        Collection.InitializeDependency<UPlanetGroundFeature>();
    UGenerationFieldFeature* Field = Collection.InitializeDependency<UGenerationFieldFeature>();
    if (!Field)
    {
        UE_LOG(LogTemp, Warning, TEXT("Upheaval needs -PastureFeatures=GenerationField as well"));
        return;
    }
    Previous = Field->GetSource();
    Field->SetSource([this](genfield::Field& Next) { return Fill(Next); });
    if (Water)
    {
        Water->SetUnwrap([this](const genfield::Ground& Outer) -> const genfield::Ground* {
            return Built && &Outer == Built.get() ? Built->base().get() : nullptr;
        });
        Water->SetFlowFilter([this](const course::Ground& Network, course::Flow& Flow) {
            // The last terrain the field applied: a newer one being built must not undo its dams meanwhile.
            if (AppliedTerrain && AppliedTerrain->network() == &Network)
                AppliedTerrain->filter(Flow);
        });
    }
}

void UUpheavalFeature::Deinitialize()
{
    if (UGenerationFieldFeature* Field = GetWorld() ? GetWorld()->GetSubsystem<UGenerationFieldFeature>() : nullptr)
        Field->SetSource(Previous);
    if (Water)
    {
        Water->SetUnwrap({});
        Water->SetFlowFilter({});
    }
    Previous = {};
    Water = nullptr;
    AppliedTerrain.reset();
    Super::Deinitialize();
}

void UUpheavalFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    bServer = World.GetNetMode() != NM_Client;
    if (!bServer)
        return;
    FActorSpawnParameters Params;
    Params.bDeferConstruction = true;
    auto* Spawned = World.SpawnActor<AUpheavalLog>(AUpheavalLog::StaticClass(), FTransform::Identity, Params);
    if (!Spawned)
        return;
    const UpheavalArt::FRequest Request = UpheavalArt::FromCommandLine(FCommandLine::Get());
    Spawned->Configure(Request);
    Definition = Spawned;
    Spawned->FinishSpawning(FTransform::Identity);
    UE_LOG(LogTemp, Display, TEXT("Upheaval server: script %s, %.2f s per step%s"), *Request.Script, Request.Rate,
           Request.bPersist ? TEXT(", journal kept") : TEXT(""));
    // The field may wait for the plan: ask it again now that the log exists.
    if (AGenerationField* Field = AGenerationField::Find(&World))
        Field->Refresh();
}

void UUpheavalFeature::HorseReady(AHorseRunner& Horse)
{
    AddReplicatedComponent<UUpheavalRescue>(Horse);
}

upheaval::Site UUpheavalFeature::SiteFor(const genfield::Field& Next) const
{
    (void)Next;
    const UPlanetGroundFeature* Planet = GetWorld() ? GetWorld()->GetSubsystem<UPlanetGroundFeature>() : nullptr;
    if (Planet && Planet->IsReady())
    {
        const planetground::Snapshot& Snap = Planet->GetSnapshot();
        const planetground::Anchor& A = Planet->GetAnchor();
        const int Cell = Snap.world->grid.nearest(planet::cube(A.face, A.u, A.v));
        return upheaval::fromPlanet(Snap, A.face, Cell);
    }
    return upheaval::authoredSite();
}

void UUpheavalFeature::Plan(const genfield::Field& Next, const course::Ground* Network)
{
    if (!Definition || Definition->GetClock().bPlanned)
        return;
    const UpheavalArt::FRequest& Request = Definition->GetRequest();
    JournalFile = UpheavalArt::JournalPath(Request.Script, Next);
    if (Request.bPersist)
    {
        FString Text;
        if (FFileHelper::LoadFileToString(Text, *JournalFile))
        {
            upheaval::Log Loaded;
            int LoadedStep = 0;
            std::string Error;
            if (upheaval::load(TCHAR_TO_UTF8(*Text), Next.layout, Loaded, LoadedStep, Error))
            {
                Definition->Restore(Loaded, LoadedStep);
                UE_LOG(LogTemp, Display, TEXT("Upheaval journal %s: %d events, step %d, log %016llx"), *JournalFile, int32(Loaded.events.size()), LoadedStep,
                       upheaval::digest(Loaded));
                return;
            }
            // Kept aside, not overwritten by the new history.
            const FString Bad = JournalFile + TEXT(".bad");
            IFileManager::Get().Move(*Bad, *JournalFile, true, true);
            UE_LOG(LogTemp, Error, TEXT("Upheaval journal %s refused: %s. Kept as %s; starting a new history."), *JournalFile, UTF8_TO_TCHAR(Error.c_str()), *Bad);
        }
    }
    std::vector<upheaval::Event> Planned;
    if (Request.Script.Equals(TEXT("Drill"), ESearchCase::IgnoreCase))
        Planned = upheaval::drill(Next.layout, FMath::Max(Request.Start, 40));
    else if (Request.Script.Equals(TEXT("Planet"), ESearchCase::IgnoreCase))
        Planned = upheaval::fromHistory(SiteFor(Next), Next.layout, Next.seed, Request.Start);
    else if (!Request.Script.Equals(TEXT("None"), ESearchCase::IgnoreCase))
        Planned = upheaval::showcase(Next.layout, Network, Request.Start);
    for (const upheaval::Event& E : Planned)
        if (const FString Why = Definition->Append(E, Next.layout); !Why.IsEmpty())
            UE_LOG(LogTemp, Warning, TEXT("Upheaval: the %s at step %d was refused: %s"), UTF8_TO_TCHAR(upheaval::name(E.kind)), E.step, *Why);
    Definition->MarkPlanned();
    UE_LOG(LogTemp, Display, TEXT("Upheaval planned %d events (%s), log %016llx"), int32(Planned.size()), *Request.Script, Definition->GetClock().LogDigest);
}

bool UUpheavalFeature::Fill(genfield::Field& Next)
{
    if (Previous && !Previous(Next))
        return false; // Wait for the wrapped source, such as the watercourse or a planet snapshot.
    const course::Ground* Network = Water && Water->GetNetwork() && Water->GetNetwork() == Next.ground.get() ? Water->GetNetwork() : nullptr;
    if (bServer)
    {
        if (!Definition)
            return false; // OnWorldBeginPlay refreshes the field once the log exists.
        Plan(Next, Network);
        History = Definition->GetLog();
        Step = Definition->GetClock().Step;
        bHasLog = true;
    }
    if (!bHasLog)
        return false; // Wait for the server's planned log.
    const int32 Wanted = upheaval::appliedCount(History, Step);
    const uint64 Digest = upheaval::digest(History, Wanted);
    const TArray<double> Layout = GenerationFieldMesh::PackLayout(Next.layout);
    const FIntPoint Patches(Next.layout.patchesX, Next.layout.patchesY);
    if (Built && BuiltOn == Next.ground.get() && BuiltCount == Wanted && BuiltDigest == Digest && BuiltLayout == Layout && BuiltPatches == Patches)
    {
        Next.ground = Built; // The same pointer, so the field does not rebuild for nothing.
        if (!bApplied)
            QueueApply();
        return true;
    }
    const double Start = FPlatformTime::Seconds();
    Built = upheaval::build(Next, Network, SiteFor(Next), History, Wanted);
    BuiltOn = Next.ground.get();
    BuiltCount = Wanted;
    BuiltDigest = Digest;
    BuiltLayout = Layout;
    BuiltPatches = Patches;
    Next.ground = Built;
    BuiltField = Next;
    bApplied = false;
    UE_LOG(LogTemp, Display, TEXT("Upheaval terrain: %d of %d events over %s ground (%s site), %d props, %.1f ms"), Wanted, int32(History.events.size()),
           Network ? TEXT("watercourse") : Built->base() ? TEXT("the field's") : TEXT("preset"), UTF8_TO_TCHAR(Built->site().source.c_str()),
           int32(Built->solidsAndProps().size()), (FPlatformTime::Seconds() - Start) * 1000);
    QueueApply();
    return true;
}

void UUpheavalFeature::QueueApply()
{
    AGenerationField* Field = AGenerationField::Find(GetWorld());
    if (!Field || bApplyQueued)
        return;
    bApplyQueued = true;
    if (Field->IsBuilt())
    {
        // Fill runs inside the field's rebuild, before it drops the old build: ask on the next tick.
        TWeakObjectPtr<UUpheavalFeature> WeakThis(this);
        TWeakObjectPtr<AGenerationField> WeakField(Field);
        GetWorld()->GetTimerManager().SetTimerForNextTick([WeakThis, WeakField] {
            if (WeakThis.IsValid() && WeakField.IsValid())
                WeakField->WhenBuilt([WeakThis](AGenerationField& Done) {
                    if (WeakThis.IsValid())
                        WeakThis->Applied(Done);
                });
            else if (WeakThis.IsValid())
                WeakThis->bApplyQueued = false;
        });
    }
    else
    {
        TWeakObjectPtr<UUpheavalFeature> WeakThis(this);
        Field->WhenBuilt([WeakThis](AGenerationField& Done) {
            if (WeakThis.IsValid())
                WeakThis->Applied(Done);
        });
    }
}

void UUpheavalFeature::Applied(AGenerationField& Field)
{
    bApplyQueued = false;
    if (!Built || Field.Definition().ground != Built)
        return; // Replaced since; the field's next build applies the current one.
    bApplied = true;
    AppliedTerrain = Built;
    BuiltField = Field.Definition();
    AppliedCount = BuiltCount;
    LocalChecksum = Field.Checksum();
    if (!Definition)
        Definition = AUpheavalLog::Find(GetWorld());
    if (Definition)
        Definition->BuildSolids(*Built);
    Travel = Built->travel();
    const std::vector<int> Fresh = upheaval::witness(Witness, AppliedCount);
    std::vector<upheaval::Burst> Bursts;
    for (int I : Fresh)
        for (const upheaval::Burst& B : Built->bursts(size_t(I)))
            Bursts.push_back(B);
    WitnessedBursts += int32(Bursts.size());
    WitnessedEvents += int32(Fresh.size());
    const UWorld* World = GetWorld();
    if (World->GetNetMode() != NM_DedicatedServer && FApp::CanEverRender())
    {
        if (!Art)
            Art = GetWorld()->SpawnActor<AUpheavalArt>(AUpheavalArt::StaticClass(), FTransform::Identity);
        if (Art)
        {
            Art->Build(Built, BuiltField, Step);
            Art->SetStep(Step, History);
            Art->Play(Bursts);
        }
    }
    if (Water)
        Water->Refilter();
    LocalProps = upheaval::propDigest(*Built);
    if (bServer)
    {
        // Rebuilds every affected patch: the server alone logs it, for the reload check.
        const std::vector<upheaval::TileDigest> Tiles = upheaval::tileDigests(BuiltField, *Built);
        UE_LOG(LogTemp, Display, TEXT("Upheaval built on server: %d events applied at step %d, %d solids, field %016llx, props %016llx, tiles %016llx over %d patches, %d fresh"),
               AppliedCount, Step, Definition ? Definition->SolidCount() : 0, LocalChecksum, LocalProps, upheaval::tilesDigest(Tiles), int32(Tiles.size()),
               int32(Fresh.size()));
    }
    else
        UE_LOG(LogTemp, Display, TEXT("Upheaval built on client: %d events applied at step %d, %d solids, field %016llx, props %016llx, %d fresh"), AppliedCount,
               Step, Definition ? Definition->SolidCount() : 0, LocalChecksum, LocalProps, int32(Fresh.size()));
    if (bServer && Definition)
    {
        Definition->Publish(AppliedCount, LocalChecksum, LocalProps);
        RescueFresh(Fresh);
        Save();
    }
    if (!bServer && ServerClock.Applied == AppliedCount && ServerClock.FieldChecksum != 0 &&
        (ServerClock.FieldChecksum != LocalChecksum || ServerClock.PropDigest != LocalProps))
        UE_LOG(LogTemp, Error, TEXT("Upheaval desync with %d events: this client %016llx, the server %016llx"), AppliedCount, LocalChecksum,
               ServerClock.FieldChecksum);
    // The clock may have moved on while this built.
    if (upheaval::appliedCount(History, Step) != AppliedCount)
        Field.Refresh();
}

void UUpheavalFeature::RescueFresh(const std::vector<int>& Fresh)
{
    if (Fresh.empty())
        return;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
    {
        AHorseRunner* Horse = *It;
        UUpheavalRescue* Rescue = Horse->FindComponentByClass<UUpheavalRescue>();
        if (!Rescue)
            continue;
        const FVector At = Horse->GetActorLocation();
        for (int I : Fresh)
        {
            if (!Built->rescues(size_t(I), At.X, At.Y, Travel))
                continue;
            bool bFound = false;
            const upheaval::P2 R = Built->refuge(size_t(I), Travel, &bFound);
            const double Half = Horse->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
            const double Z = (Travel.inside(R.x, R.y) ? Built->surface(R.x, R.y) : BuiltField.layout.baseZ) + Half + 10;
            Rescue->Rescue(FVector(R.x, R.y, Z), I);
            UE_LOG(LogTemp, Display, TEXT("Upheaval: rescued a horse from the %s (event %d) at %s to %s%s"), UTF8_TO_TCHAR(upheaval::name(History.events[size_t(I)].kind)),
                   I, *At.ToCompactString(), *FVector(R.x, R.y, Z).ToCompactString(), bFound ? TEXT("") : TEXT(" (the arena floor: no refuge on the field)"));
            break;
        }
    }
}

FString UUpheavalFeature::RequestRescue(AHorseRunner& Horse)
{
    if (!bServer || !IsReady())
        return TEXT("the land is not built yet");
    const FVector At = Horse.GetActorLocation();
    const double Feet = At.Z - Horse.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    const bool bOnField = Travel.inside(At.X, At.Y);
    const bool bSunk = bOnField && Built->surface(At.X, At.Y) - Feet > 30;
    if (!bOnField || (Travel.reachable(At.X, At.Y) && !bSunk))
        return TEXT("you can ride out from here");
    // Only somewhere an event changed: a rescue is no ride across the field from any pond or ledge.
    size_t Best = 0;
    double Closest = 1e300;
    for (size_t I = 0; I < Built->imprints().size(); ++I)
    {
        const upheaval::Imprint& M = Built->imprints()[I];
        const double D = FVector2D::Distance(FVector2D(At), FVector2D(M.cx, M.cy));
        if (Built->closeTo(I, At.X, At.Y) && D < Closest)
            Closest = D, Best = I;
    }
    if (Closest == 1e300)
        return TEXT("nothing has happened here");
    bool bFound = false;
    const upheaval::P2 R = Built->refuge(Best, Travel, &bFound);
    const double Z = (Travel.inside(R.x, R.y) ? Built->surface(R.x, R.y) : BuiltField.layout.baseZ) + Horse.GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 10;
    if (UUpheavalRescue* Rescue = Horse.FindComponentByClass<UUpheavalRescue>())
        Rescue->Rescue(FVector(R.x, R.y, Z), int32(Best));
    UE_LOG(LogTemp, Display, TEXT("Upheaval: rescued a trapped horse at %s to (%.0f, %.0f) on request"), *At.ToCompactString(), R.x, R.y);
    return FString();
}

void UUpheavalFeature::Save() const
{
    if (!Definition || !Definition->GetRequest().bPersist || JournalFile.IsEmpty())
        return;
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(JournalFile), true);
    const std::string Text = upheaval::save(History, Step);
    // Written whole to a temporary file, then moved over the journal.
    const FString Temp = JournalFile + TEXT(".tmp");
    if (FFileHelper::SaveStringToFile(UTF8_TO_TCHAR(Text.c_str()), *Temp))
        IFileManager::Get().Move(*JournalFile, *Temp, true, true);
}

void UUpheavalFeature::LogArrived(const upheaval::Log& InLog, const FUpheavalClock& InClock)
{
    if (bServer)
        return;
    ServerClock = InClock;
    if (!InClock.bPlanned)
        return;
    const bool bFirst = !bHasLog;
    History = InLog;
    Step = InClock.Step;
    bHasLog = true;
    AGenerationField* Field = AGenerationField::Find(GetWorld());
    if (bFirst || upheaval::appliedCount(History, Step) != BuiltCount)
    {
        if (Field)
            Field->Refresh();
    }
    if (Art)
        Art->SetStep(Step, History);
    if (bApplied && ServerClock.Applied == AppliedCount && ServerClock.FieldChecksum != 0 &&
        (ServerClock.FieldChecksum != LocalChecksum || ServerClock.PropDigest != LocalProps))
        UE_LOG(LogTemp, Error, TEXT("Upheaval desync with %d events: this client %016llx, the server %016llx"), AppliedCount, LocalChecksum,
               ServerClock.FieldChecksum);
}

void UUpheavalFeature::StepTo(int32 InStep)
{
    if (!bServer)
        return;
    Step = InStep;
    if (Definition)
        History = Definition->GetLog();
    if (upheaval::appliedCount(History, Step) != BuiltCount)
        if (AGenerationField* Field = AGenerationField::Find(GetWorld()))
            Field->Refresh();
    if (Art)
        Art->SetStep(Step, History);
    if (Step % 10 == 0)
    {
        UE_LOG(LogTemp, Display, TEXT("Upheaval step %d: %d of %d events applied"), Step, AppliedCount, int32(History.events.size()));
        Save();
    }
}

bool UUpheavalFeature::CueShowing(int32 Event) const
{
    if (Event < 0 || Event >= int32(History.events.size()))
        return false;
    const upheaval::Event& E = History.events[size_t(Event)];
    return upheaval::cueSupported(E.kind) && E.cue > 0 && Step >= E.step - E.cue && Step < E.step;
}

bool UUpheavalFeature::DigestsMatch() const
{
    if (bServer)
        return IsReady();
    return IsReady() && ServerClock.Applied == AppliedCount && ServerClock.FieldChecksum == LocalChecksum && ServerClock.PropDigest == LocalProps &&
           ServerClock.LogDigest == upheaval::digest(History);
}

namespace
{
// Upheaval.Trigger Kind [X Y]: the server adds an event at the first local horse (or X Y), landing after
// its cue. Upheaval.Rescue: ask the server to take your horse out of a place it cannot ride out of.
FAutoConsoleCommandWithWorldAndArgs GUpheavalTrigger(
    TEXT("Upheaval.Trigger"), TEXT("Server: adds an uplift, subsidence, avalanche, landslide or lava event at your horse, or at X Y."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
        AUpheavalLog* Log = World ? AUpheavalLog::Find(World) : nullptr;
        const AGenerationField* Field = World ? AGenerationField::Find(World) : nullptr;
        upheaval::Kind Kind;
        if (!Log || !Field || !Log->HasAuthority() || Args.Num() < 1 || !upheaval::parseKind(TCHAR_TO_UTF8(*Args[0].ToLower()), Kind))
        {
            UE_LOG(LogTemp, Warning, TEXT("Upheaval.Trigger uplift|subsidence|avalanche|landslide|lava [X Y], on the server"));
            return;
        }
        FVector At = FVector::ZeroVector;
        if (Args.Num() >= 3)
            At = FVector(FCString::Atod(*Args[1]), FCString::Atod(*Args[2]), 0);
        else if (const APlayerController* PC = World->GetFirstPlayerController(); PC && PC->GetPawn())
            At = PC->GetPawn()->GetActorLocation();
        upheaval::Event E;
        E.kind = Kind;
        E.cue = upheaval::cueSupported(Kind) ? 6 : 0;
        E.step = Log->GetClock().Step + FMath::Max(1, E.cue);
        if (const upheaval::Log Current = Log->GetLog(); !Current.events.empty())
            E.step = FMath::Max(E.step, Current.events.back().step);
        E.x = int32(At.X), E.y = int32(At.Y);
        E.size = Kind == upheaval::Kind::Uplift ? 450 : 280;
        E.magnitude = Kind == upheaval::Kind::Uplift ? 200 : Kind == upheaval::Kind::LavaFlow ? 45 : 90;
        E.salt = uint32(FPlatformTime::Cycles());
        const FString Why = Log->Append(E, Field->Definition().layout);
        UE_LOG(LogTemp, Display, TEXT("Upheaval.Trigger %s at (%d, %d) step %d: %s"), UTF8_TO_TCHAR(upheaval::name(Kind)), E.x, E.y, E.step,
               Why.IsEmpty() ? TEXT("added") : *Why);
    }));

FAutoConsoleCommandWithWorldAndArgs GUpheavalRescue(TEXT("Upheaval.Rescue"), TEXT("Asks the server to take your horse out of a place it cannot ride out of."),
                                                    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World) {
                                                        const APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
                                                        if (UUpheavalRescue* Rescue = PC && PC->GetPawn() ? PC->GetPawn()->FindComponentByClass<UUpheavalRescue>() : nullptr)
                                                            Rescue->ServerRequestRescue();
                                                    }));
} // namespace
