#include "Features/Weather/HorseWeathering.h"
#include "Components/CapsuleComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/Weather/WeatherState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/WorldSettings.h"
#include "Pasture.h"

namespace
{
TMap<TObjectKey<UWorld>, Weather::FSurfaceClassifier>& Classifiers()
{
    static TMap<TObjectKey<UWorld>, Weather::FSurfaceClassifier> Map;
    return Map;
}

const FName HoofBones[] = {TEXT("Hoof_F_L"), TEXT("Hoof_F_R"), TEXT("Hoof_H_L"), TEXT("Hoof_H_R")};
constexpr int32 PoolSize = 360;
const FTransform Hidden(FQuat::Identity, FVector(0, 0, -100000), FVector(0.001));
} // namespace

namespace Weather
{
void SetSurfaceClassifier(const UWorld* World, FSurfaceClassifier Classifier)
{
    if (World)
        Classifiers().Add(const_cast<UWorld*>(World), MoveTemp(Classifier));
}

ESurface SurfaceAt(const UWorld* World, const FVector& Hoof)
{
    if (const auto* Found = World ? Classifiers().Find(const_cast<UWorld*>(World)) : nullptr)
        return (*Found)(Hoof);
    return ESurface::Grass;
}

void Wear(FCoat& C, const FExposure& E, float Dt)
{
    const float Pace = FMath::Clamp(E.Speed / 900.f, 0.f, 1.f);
    const float Clear = FMath::Clamp(E.Sun * (1 - E.Air.Cloud), 0.f, 1.f);
    const float Dry = (0.004f + 0.014f * Clear + 0.004f * E.Air.Wind + 0.004f * Pace) * (1 - E.Air.Rain);
    const bool bSoft = E.Surface == ESurface::Trail || E.Surface == ESurface::Grass;
    // Water reaches the legs first: wading soaks them in a second, puddles splash them at speed.
    const float Splash = bSoft ? E.Ground.Puddle * Pace * 0.12f : 0;
    C.LegWet += ((E.Immersion * 3.f + E.Air.Rain * 0.05f + Splash) * (1 - C.LegWet) - Dry * 0.8f * C.LegWet) * Dt;
    // Rain catches the back; melting snow runs down the coat.
    const float Melt = C.Snow * (1 - E.Air.Cold) * 0.02f;
    C.BodyWet += ((E.Air.Rain * 0.035f + Melt) * (1 - C.BodyWet) - Dry * C.BodyWet) * Dt;
    // Mud builds on wet soil at speed, dries on but washes off in the stream and slowly in the rain.
    const float Soil = bSoft ? FMath::Max(0.f, E.Ground.Wet - 0.3f) * (E.Surface == ESurface::Trail ? 1.f : 0.45f) : 0;
    C.Mud += (Soil * Pace * 0.09f * (1 - C.Mud) - C.Mud * (E.Immersion * 0.35f + E.Air.Rain * 0.01f + 0.0015f)) * Dt;
    // Dust from a dry trail; any water lays it.
    const float Dusty = E.Surface == ESurface::Trail ? (1 - E.Ground.Wet) * (1 - E.Ground.Snow) : 0;
    C.Dust += (Dusty * Pace * 0.025f * (1 - C.Dust) - C.Dust * ((C.LegWet + E.Air.Rain) * 0.12f + 0.004f)) * Dt;
    // Snow settles on the back while it falls and the horse stands; a gallop shakes it loose.
    C.Snow += (E.Air.Snow * 0.035f * (1 - C.Snow) - C.Snow * (Pace > 0.75f ? 0.08f : 0.f) - Melt) * Dt;
    for (float* V : {&C.LegWet, &C.BodyWet, &C.Mud, &C.Dust, &C.Snow})
        *V = FMath::Clamp(*V, 0.f, 1.f);
}
} // namespace Weather

UHorseWeathering::UHorseWeathering()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PostUpdateWork; // after animation has posed the hooves
}

UHorseWeathering* UHorseWeathering::Find(const UWorld* World)
{
    const auto* Settings = World ? World->GetWorldSettings() : nullptr;
    return Settings ? Settings->FindComponentByClass<UHorseWeathering>() : nullptr;
}

void UHorseWeathering::OnRegister()
{
    Super::OnRegister();
    if (Prints || !PrintMesh)
        return;
    Prints = NewObject<UInstancedStaticMeshComponent>(GetOwner(), TEXT("Hoofprints"));
    Prints->SetMobility(EComponentMobility::Movable);
    Prints->SetStaticMesh(PrintMesh);
    Prints->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Prints->SetCastShadow(false);
    Prints->bAffectDistanceFieldLighting = false;
    Prints->NumCustomDataFloats = 3;
    Prints->SetCullDistances(3000, 4500);
    Prints->RegisterComponent();
    TArray<FTransform> Start;
    Start.Init(Hidden, PoolSize);
    Prints->AddInstances(Start, false, true);
    PrintState.SetNum(PoolSize);
}

void UHorseWeathering::Plant(AHorseRunner& Horse, const FVector& Hoof, float Yaw, bool bHeavy)
{
    UWorld* World = GetWorld();
    const Weather::ESurface Surface = Weather::SurfaceAt(World, Hoof);
    const float Speed = Horse.GetVelocity().Size2D();
    Planted.Broadcast({&Horse, Hoof, Surface, Speed, bHeavy});
    if (!Prints)
        return;

    Weather::FNow Now;
    Weather::Now(World, Now);
    const FRider* Rider = Riders.Find(&Horse);
    // What the ground keeps: packed snow, soft mud, a faint scuff of dust, or a wet hoof on timber.
    int32 Kind = -1;
    float Life = 0;
    if (Surface == Weather::ESurface::Water)
        return;
    if (Now.Ground.Snow > 0.25f && Surface != Weather::ESurface::Wood)
        Kind = 2, Life = 160.f / (1 + 4 * Now.Air.Snow);
    else if (Surface == Weather::ESurface::Wood || Surface == Weather::ESurface::Stone)
    {
        if (Rider && (Rider->Coat.Mud > 0.25f || Rider->Coat.LegWet > 0.6f))
            Kind = 1, Life = 25;
    }
    else if (Now.Ground.Wet > 0.3f)
        Kind = 1, Life = 150.f * (1 - 0.5f * Now.Air.Rain);
    else if (Surface == Weather::ESurface::Trail)
        Kind = 0, Life = 35;
    if (Kind < 0)
        return;

    FHitResult Hit;
    FCollisionQueryParams Params(SCENE_QUERY_STAT(Hoofprint), true, &Horse);
    if (!World->LineTraceSingleByChannel(Hit, Hoof + FVector(0, 0, 40), Hoof - FVector(0, 0, 60), ECC_Visibility, Params))
        return;
    const FQuat Align = FQuat::FindBetweenNormals(FVector::UpVector, Hit.ImpactNormal) * FRotator(0, Yaw, 0).Quaternion();
    const float Depth = (bHeavy ? 1.25f : 1.f) * FMath::Lerp(0.85f, 1.15f, FMath::Clamp(Speed / 900.f, 0.f, 1.f));
    const int32 I = NextPrint;
    NextPrint = (NextPrint + 1) % PoolSize;
    PrintState[I] = {0, Life, uint8(Kind)};
    Prints->UpdateInstanceTransform(I, FTransform(Align, Hit.ImpactPoint + Hit.ImpactNormal * 0.35f, FVector(Depth, Depth, 1)), true, true, true);
    // Birth time, life and surface: the material fades each print out by itself.
    Prints->SetCustomDataValue(I, 0, World->GetTimeSeconds(), false);
    Prints->SetCustomDataValue(I, 1, float(Kind), false);
    Prints->SetCustomDataValue(I, 2, Life, true);
}

void UHorseWeathering::Paint(AHorseRunner& Horse, const Weather::FCoat& Coat)
{
    const float Values[] = {Coat.LegWet, Coat.BodyWet, Coat.Mud, Coat.Dust, Coat.Snow};
    TInlineComponentArray<USkeletalMeshComponent*> Meshes(&Horse);
    for (USkeletalMeshComponent* Mesh : Meshes)
    {
        const TArray<float>& Current = Mesh->GetCustomPrimitiveData().Data;
        bool bChanged = Current.Num() < FirstSlot + 5;
        for (int32 I = 0; I < 5 && !bChanged; ++I)
            bChanged = FMath::Abs(Current[FirstSlot + I] - Values[I]) > 0.01f;
        if (bChanged)
            Mesh->SetCustomPrimitiveDataFloat(FirstSlot, Values[0]),
                Mesh->SetCustomPrimitiveDataVector4(FirstSlot + 1, FVector4(Values[1], Values[2], Values[3], Values[4]));
    }
}

void UHorseWeathering::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(DeltaTime, TickType, Tick);
    UWorld* World = GetWorld();
    Weather::FNow Now;
    if (!Weather::Now(World, Now))
        return;
    const float Dt = FMath::Min(DeltaTime, 0.1f);
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
    {
        AHorseRunner& Horse = **It;
        FRider& Rider = Riders.FindOrAdd(&Horse);
        if (!Rider.Mesh.IsValid())
        {
            TInlineComponentArray<USkeletalMeshComponent*> Meshes(&Horse);
            for (auto* Mesh : Meshes)
                if (Mesh->DoesSocketExist(HoofBones[0]))
                    Rider.Mesh = Mesh;
        }
        const FVector Feet = Horse.GetActorLocation() - FVector(0, 0, Horse.GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
        Weather::FExposure Exposure;
        Exposure.Air = Now.Air;
        Exposure.Ground = Now.Ground;
        Exposure.Surface = Weather::SurfaceAt(World, Feet);
        Exposure.Speed = Horse.GetVelocity().Size2D();
        Exposure.Immersion = Exposure.Surface == Weather::ESurface::Water ? 1.f : 0.f;
        Exposure.Sun = Now.Daylight;
        Weather::Wear(Rider.Coat, Exposure, Dt);
        Paint(Horse, Rider.Coat);

        const bool bFalling = Horse.GetCharacterMovement()->IsFalling();
        const float Yaw = Horse.GetActorRotation().Yaw;
        auto* Mesh = Rider.Mesh.Get();
        if (Rider.bFalling && !bFalling && Mesh)
            for (const FName& Bone : HoofBones)
                Plant(Horse, Mesh->GetSocketLocation(Bone), Yaw, true);
        Rider.bFalling = bFalling;
        if (!Mesh || bFalling || Exposure.Speed < 20)
            continue;
        // A hoof plants when it comes back to the ground after lifting clear of it.
        for (int32 H = 0; H < 4; ++H)
        {
            const float Height = Mesh->GetSocketLocation(HoofBones[H]).Z - Feet.Z;
            FHoof& Hoof = Rider.Hooves[H];
            Hoof.Lifted = FMath::Min(Hoof.Lifted + Dt * 2.f, Height); // ground reference relaxes slowly
            if (Hoof.bDown && Height > Hoof.Lifted + 7)
                Hoof.bDown = false;
            else if (!Hoof.bDown && Height < Hoof.Lifted + 2.5f)
            {
                Hoof.bDown = true;
                Plant(Horse, Mesh->GetSocketLocation(HoofBones[H]), Yaw, false);
            }
        }
    }
    for (auto It = Riders.CreateIterator(); It; ++It)
        if (!It.Key().IsValid())
            It.RemoveCurrent();
}
