#include "Features/WaterWake/WaterWake.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "EngineUtils.h"
#include "Features/RideNaqeeb/RideNaqeeb.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Pasture.h"
#include "TextureResource.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
constexpr int32 DropCount = 480;
constexpr float LegWidth = 9;
const FTransform WakeHidden(FQuat::Identity, FVector(0, 0, -100000), FVector(0.001));
} // namespace

UWaterWakeFeature::UWaterWakeFeature()
{
    bEnabledByDefault = true;
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Mesh(TEXT("/Game/Features/WaterWake/Bead.Bead"));
    Drop = Mesh.Object;
}

void UWaterWakeFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_DedicatedServer || !FApp::CanEverRender() || !Drop ||
        UWorld::RemovePIEPrefix(World.GetMapName()) != TEXT("PineTrail"))
        return;
    for (TActorIterator<AStaticMeshActor> It(&World); It; ++It)
    {
        UStaticMeshComponent* Sheet = It->GetStaticMeshComponent();
        if (!Sheet->GetStaticMesh() || Sheet->GetStaticMesh()->GetFName() != TEXT("Water"))
            continue;
        auto* Wake = NewObject<UWaterWake>(World.GetWorldSettings(), TEXT("WaterWake"));
        // The channel runs along x = -400, and Stream moves its pattern at 130 cm/s.
        Wake->Setup(*Sheet, *Drop, -400, 130);
        Wake->RegisterComponent();
        return;
    }
}

UWaterWake::UWaterWake()
{
    PrimaryComponentTick.bCanEverTick = true;
    // After the horses have posed, so water parts where a leg is drawn.
    PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

UWaterWake* UWaterWake::Find(const UWorld* World)
{
    return World ? World->GetWorldSettings()->FindComponentByClass<UWaterWake>() : nullptr;
}

void UWaterWake::Setup(UStaticMeshComponent& Sheet, UStaticMesh& Drop, double Middle, double Flow)
{
    Level = Sheet.Bounds.Origin.Z;
    Field = wake::Ripples(float(Middle - wake::kWidth / 2), float(Flow));
    Picture = UTexture2D::CreateTransient(wake::kAcross, wake::kAlong, PF_FloatRGBA);
    Picture->SRGB = false;
    Picture->Filter = TF_Bilinear;
    Picture->AddressX = TA_Clamp;
    Picture->AddressY = TA_Wrap;
    Picture->UpdateResource();
    Skin = Sheet.CreateDynamicMaterialInstance(0);
    if (Skin)
        Skin->SetTextureParameterValue(TEXT("Ripples"), Picture);

    Pool = NewObject<UInstancedStaticMeshComponent>(GetOwner());
    Pool->SetMobility(EComponentMobility::Movable);
    Pool->SetStaticMesh(&Drop);
    Pool->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Pool->SetCastShadow(false);
    Pool->bAffectDistanceFieldLighting = false;
    Pool->SetCullDistances(4500, 6000);
    Pool->RegisterComponent();
    TArray<FTransform> Start;
    Start.Init(WakeHidden, DropCount);
    Pool->AddInstances(Start, false, true);
    Air.SetNum(DropCount);
}

void UWaterWake::Throw(const FVector& At, const FVector& Velocity, float Size)
{
    wake::Drop& One = Air[Next];
    Next = (Next + 1) % Air.Num();
    One = {float(At.X), float(At.Y), float(At.Z), float(Velocity.X), float(Velocity.Y), float(Velocity.Z), Size, 0};
}

void UWaterWake::Splash(const FVector& Hoof, const FVector& Velocity, float Much)
{
    const FVector At(Hoof.X, Hoof.Y, Level);
    Field.strike(At.X, At.Y, 9 + 8 * Much, .7f + 3.2f * Much);
    if (Much < .06f)
        return;
    Field.whiten(At.X, At.Y, 8 + 9 * Much, .3f + .8f * Much);
    const FVector Along(Velocity.X, Velocity.Y, 0);
    // A crown of water stands up around the hoof and leans the way it was going. A few slow gouts hold
    // most of the water. The many fine drops fly far.
    const int32 Count = FMath::RoundToInt32(6 + 40 * Much);
    for (int32 I = 0; I < Count; ++I)
    {
        const float Fine = Random.FRand();
        const float Angle = 2 * UE_PI * (I + Random.FRand()) / Count;
        const FVector Out(FMath::Cos(Angle), FMath::Sin(Angle), 0);
        const float Reach = (35 + 150 * Much) * (.45f + .8f * Fine);
        const float Up = (95 + 260 * Much) * (.55f + .6f * Fine) * Random.FRandRange(.7f, 1.1f);
        Throw(At + Out * (4 + 7 * Much), Out * Reach + Along * Random.FRandRange(.12f, .5f) + FVector(0, 0, Up),
              FMath::Lerp(1.6f, .16f, FMath::Pow(Fine, .42f)) * (.55f + .6f * Much));
    }
}

void UWaterWake::Stir(const AHorseRunner& Horse, FLegs& Legs, float Dt)
{
    const auto* Naqeeb = Horse.FindComponentByClass<UNaqeebMesh>();
    if (!Naqeeb)
        return;
    const auto Hooves = Naqeeb->GetHooves();
    const double Speed = Horse.GetVelocity().Size2D();
    for (int32 L = 0; L < 4; ++L)
    {
        FLeg& Leg = Legs.Leg[L];
        const FVector At(Hooves[L].at.x, Hooves[L].at.y, Hooves[L].at.z), Was = Leg.At;
        const FVector Velocity = (At - Was) / Dt;
        const bool bKnown = Leg.bKnown && FVector::DistSquared(At, Was) < FMath::Square(60 + 2500 * Dt);
        Leg.At = At;
        Leg.bKnown = true;
        if (!bKnown || !Field.covers(At.X, At.Y, 40))
        {
            Leg.Drip = 0;
            continue;
        }
        const bool bIn = At.Z < Level, bWas = Was.Z < Level;
        if (bIn && !bWas)
            Splash(At, Velocity, wake::splash(float(-FMath::Min(Velocity.Z, Leg.Rose)), float(Velocity.Size2D())));
        else if (!bIn && bWas)
        {
            // Lifting out draws up a little water, which then runs off the hoof.
            Field.strike(At.X, At.Y, 10, -.8f);
            Leg.Drip = .55f;
        }
        Leg.Rose = Velocity.Z;
        // In midstream a hoof stays under between strides, and still drives water up as it meets the bed.
        const bool bStruck = Hooves[L].steps != Leg.Steps;
        Leg.Steps = Hooves[L].steps;
        if (bStruck && bIn && bWas)
            Splash(At, Horse.GetVelocity() * .8f, wake::gush(float(Hooves[L].landed), float(Level - At.Z)));
        if (bIn && bWas)
        {
            Field.wade(Was.X, Was.Y, At.X, At.Y, LegWidth, Dt);
            // A leg that ploughs through fast throws a sheet ahead of it and leaves the water white.
            const float Plough = FMath::Clamp(float(Velocity.Size2D() - 170) / 700, 0.f, 1.f);
            if (Plough > 0)
            {
                Field.whiten(At.X, At.Y, LegWidth, Plough * 6 * Dt);
                Leg.Owed += Plough * 240 * Dt;
                const FVector Ahead = Velocity.GetSafeNormal2D(), Side(-Ahead.Y, Ahead.X, 0);
                for (; Leg.Owed >= 1; Leg.Owed -= 1)
                {
                    const float Lean = Random.FRandRange(-1, 1);
                    Throw(FVector(At.X, At.Y, Level) + Ahead * 8 + Side * Lean * 8,
                          Ahead * float(Velocity.Size2D()) * Random.FRandRange(.35f, .8f) + Side * Lean * 170 +
                              FVector(0, 0, Random.FRandRange(60, 140 + 280 * Plough)),
                          .2f + 1.1f * FMath::Square(Random.FRand()));
                }
            }
        }
        else if (!bIn && Leg.Drip > 0)
        {
            Leg.Drip -= Dt;
            Leg.Owed += Dt * (Speed > 400 ? 26 : 13);
            for (; Leg.Owed >= 1; Leg.Owed -= 1)
                Throw(At + FVector(Random.FRandRange(-4, 4), Random.FRandRange(-4, 4), Random.FRandRange(0, 9)), Velocity * .55f,
                      Random.FRandRange(.18f, .38f));
        }
    }
}

void UWaterWake::Fly(float Dt)
{
    TArray<FTransform> Shown;
    Shown.Reserve(Air.Num());
    const int32 Before = Flying;
    Flying = 0;
    for (wake::Drop& One : Air)
    {
        if (One.size <= 0)
        {
            Shown.Add(WakeHidden);
            continue;
        }
        // A drop thrown this frame has only just left the water.
        if (One.fly(One.age == 0 ? FMath::Min(Dt, 1.f / 60) : Dt, float(Level)) || One.age > 2.5f)
        {
            Field.strike(One.x, One.y, 7 + 3 * One.size, .35f + 1.1f * One.size);
            One.size = 0;
            Shown.Add(WakeHidden);
            continue;
        }
        ++Flying;
        // Water stretches along its path when fast and gathers into a bead at the top of its arc.
        const FVector Way(One.vx, One.vy, One.vz);
        const float Fast = float(Way.Size());
        const float Long = 1 + FMath::Min(Fast / 420, 1.f), Thin = One.size / FMath::Sqrt(Long);
        // It leaves the water as a gout and sheds itself on the way.
        const float Grown = FMath::Min(1.f, One.age * 14 + .3f) * FMath::Exp(-1.3f * One.size * One.age);
        Shown.Emplace(FQuat::FindBetweenVectors(FVector::UpVector, Way.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector)),
                      FVector(One.x, One.y, One.z), FVector(Thin, Thin, One.size * Long) * Grown);
    }
    if (Flying || Before)
        Pool->BatchUpdateInstancesTransforms(0, Shown, true, true, true);
}

void UWaterWake::Paint()
{
    if (!Skin || !Picture->GetResource())
        return;
    // Drift only matters within one turn of the texture, which keeps it exact however long the stream runs.
    Skin->SetVectorParameterValue(TEXT("RippleAt"), FLinearColor(Field.left, float(FMath::Fmod(Field.drift, double(wake::kLength))),
                                                                 float(Field.middle), 1));
    if (Field.still() && bPainted)
        return;
    bPainted = Field.still();
    constexpr int32 W = wake::kAcross, H = wake::kAlong;
    auto* Texels = new FFloat16Color[W * H]();
    const float* Height = Field.heights().data();
    const float* Foam = Field.foam().data();
    if (!bPainted)
        for (int32 R = 0; R < H; ++R)
        {
            const float* Up = Height + ((R + H - 1) % H) * W;
            const float* Down = Height + ((R + 1) % H) * W;
            const float* Here = Height + R * W;
            for (int32 I = 1; I < W - 1; ++I)
            {
                const float Texel[4] = {(Here[I + 1] - Here[I - 1]) / (2 * wake::kCell), (Down[I] - Up[I]) / (2 * wake::kCell), Here[I],
                                        Foam[R * W + I]};
                FPlatformMath::VectorStoreHalf(reinterpret_cast<uint16*>(&Texels[R * W + I]), Texel);
            }
        }
    auto* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, W, H);
    Picture->UpdateTextureRegions(0, 1, Region, W * sizeof(FFloat16Color), sizeof(FFloat16Color), reinterpret_cast<uint8*>(Texels),
                                  [](uint8* Data, const FUpdateTextureRegion2D* Regions) {
                                      delete[] reinterpret_cast<FFloat16Color*>(Data);
                                      delete Regions;
                                  });
}

void UWaterWake::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(DeltaTime, TickType, Tick);
    TRACE_CPUPROFILER_EVENT_SCOPE(WaterWake);
    const APlayerController* Player = GetWorld()->GetFirstPlayerController();
    if (!Player || !Pool || DeltaTime <= 0)
        return;
    // The patch rides along with whoever is watching.
    FVector Eye;
    FRotator Gaze;
    Player->GetPlayerViewPoint(Eye, Gaze);
    const APawn* Pawn = Player->GetPawn();
    const FVector Centre = Pawn && FVector::DistSquared(Pawn->GetActorLocation(), Eye) < FMath::Square(1500) ? Pawn->GetActorLocation()
                                                                                                             : Eye + Gaze.Vector() * 400;
    Field.step(DeltaTime, Centre.Y);
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        Stir(**It, Horses.FindOrAdd(*It), DeltaTime);
    for (auto It = Horses.CreateIterator(); It; ++It)
        if (!It.Key().IsValid())
            It.RemoveCurrent();
    Fly(DeltaTime);
    Paint();
}
