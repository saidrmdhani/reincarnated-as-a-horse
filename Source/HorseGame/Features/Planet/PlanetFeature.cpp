#include "Features/Planet/PlanetFeature.h"
#include "Features/Planet/World.h"
#include "DrawDebugHelpers.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

#include "Pasture.h"
#include "UnrealClient.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Features/Planet/Region.h"
#include "EngineUtils.h"
#include "Engine/Engine.h"
#include "Net/UnrealNetwork.h"
#include "GameFramework/PlayerController.h"

void UPlanetFeature::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode()!=NM_Client)
        World.SpawnActor<APlanetAtlas>();
}

void UPlanetFeature::HorseReady(AHorseRunner& Horse)
{
    AddReplicatedComponent<UPlanetAction>(Horse);
}

APlanetAtlas::APlanetAtlas()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
}

void APlanetAtlas::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(APlanetAtlas, CompletedStep);
    DOREPLIFETIME(APlanetAtlas, Seed);
    DOREPLIFETIME(APlanetAtlas, Site);
    DOREPLIFETIME(APlanetAtlas, bBuilt);
}

void APlanetAtlas::BeginPlay()
{
    Super::BeginPlay();
    if (HasAuthority())
        FParse::Value(FCommandLine::Get(), TEXT("PlanetSeed="), Seed);
    Model = MakeShared<planet::World>(Seed,3);
    for (int32 Step = 0; Step < 120; ++Step)
        Model->tick();
    if (HasAuthority())
    {
        double Best = -2;
        for (int32 I=0; I<Model->size(); ++I)
        {
            const auto& C = Model->cells[I];
            double Score = C.area + FMath::Min(C.h, 2000.)*.002;
            if (C.down >= 0 && Score > Best)
            {
                Site = I;
                Best = Score;
            }
        }
    }
    if (Model->grid.points.size() > static_cast<size_t>(Site))
    {
        auto P = Model->grid.points[Site];
        Orientation = FQuat::FindBetweenNormals(FVector(P.x,P.y,P.z),FVector(-1,-.45,.2).GetSafeNormal());
    }
    if (HasAuthority() && FParse::Param(FCommandLine::Get(), TEXT("PlanetPersist")))
    {
        SavePath = FPaths::ProjectSavedDir() / FString::Printf(TEXT("Planet-v2-%d.txt"), Seed);
        TArray<FString> Lines;
        if (FFileHelper::LoadFileToStringArray(Lines,*SavePath) && Lines.Num())
        {
            int32 Target = FCString::Atoi(*Lines[0]);
            if (Target >= 120)
            {
                for (int32 I=1; I<Lines.Num(); ++I)
                {
                    int32 Time = FCString::Atoi(*Lines[I]);
                    if (Time < CompletedStep || Time > Target)
                        continue;
                    CompletedStep = Time;
                    AdvanceModel();
                    if (Model->edit(Site,true))
                        Builds.Add(Time);
                }
                CompletedStep = Target;
                AdvanceModel();
                bBuilt = Site>=0 && Model->cells[Site].bridge;
            }
        }
    }
    UE_LOG(LogTemp, Display, TEXT("Planet seed %d at step %d, bridge %d"), Seed, CompletedStep, bBuilt);
}

void APlanetAtlas::SaveSession()
{
    if (SavePath.IsEmpty())
        return;
    FString Data = FString::FromInt(CompletedStep) + TEXT("\n");
    for (int32 Time : Builds)
        Data += FString::FromInt(Time) + TEXT("\n");
    const FString Temp = SavePath + TEXT(".tmp");
    if (!FFileHelper::SaveStringToFile(Data,*Temp) || !IFileManager::Get().Move(*SavePath,*Temp))
        UE_LOG(LogTemp, Error, TEXT("Failed to save planet to %s"), *SavePath);
}

void APlanetAtlas::DrawSurface()
{
    auto& World = *GetWorld();

    // A non-colliding specimen beside the approach. Use a common lattice on
    // all six faces, including their edges, sampling the icosphere by ray.
    constexpr int32 N = 16;
    const FVector Center(-1000, 540, 285);
    TArray<FVector> Vertices;
    TArray<int32> Groups[5];
    const FColor Palette[] = {FColor(14,58,97), FColor(38,126,161), FColor(107,155,81), FColor(163,134,95), FColor(233,238,228)};
    for (int32 Face = 0; Face < 6; ++Face)
    {
        int32 Offset = Vertices.Num();
        for (int32 Y = 0; Y <= N; ++Y)
        for (int32 X = 0; X <= N; ++X)
        {
            auto P = planet::cube(Face, 2.*X/N-1, 2.*Y/N-1);
            double H = Model->grid.field(P, [&](int I){return Model->cells[I].h;});
            Vertices.Add(Center + Orientation.RotateVector(FVector(P.x,P.y,P.z))*(220+FMath::Clamp(H*.007,0.,35.)));
            if (!X || !Y) continue;
            int32 A = Offset + Y*(N+1)+X;
            auto& Indices = Groups[H < -1300 ? 0 : H < 0 ? 1 : H < 1200 ? 2 : H < 2600 ? 3 : 4];
            if (Face >= 3)
                Indices.Append({A,A-1,A-N-2,A,A-N-2,A-N-1});
            else
                Indices.Append({A,A-N-2,A-1,A,A-N-1,A-N-2});
        }
    }
    for (int32 I=0; I<5; ++I)
        if (Groups[I].Num())
            DrawDebugMesh(&World,Vertices,Groups[I],Palette[I],false,1.05f);
    auto Surface = [&](int32 I)
    {
        auto P = Model->grid.points[I];
        return Center + Orientation.RotateVector(FVector(P.x,P.y,P.z))*(225+FMath::Clamp(Model->cells[I].h*.007,0.,35.));
    };
    for (int32 I=0; I<Model->size(); ++I)
    {
        const auto& C = Model->cells[I];
        if (C.area >= 2 && C.down >= 0)
            DrawDebugLine(&World,Surface(I),Surface(C.down),FColor(103,221,255),false,1.05f,0,2);
    }
    if (bBuilt && Site>=0)
        DrawDebugBox(&World,Surface(Site),FVector(6,18,5),FColor::Yellow,false,1.05f,0,3);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlanetTest,"HorseGame.Planet.Pause",EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPlanetTest::RunTest(const FString&)
{
    planet::World Model(73, 2);
    Model.tick(0);
    TestEqual(TEXT("Empty world"),Model.step,0);
    Model.tick(2);
    TestEqual(TEXT("One shared tick"),Model.step,1);
    return true;
}
#endif

bool APlanetAtlas::Build()
{
    if (!HasAuthority() || bBuilt || !Model || !Model->edit(Site,true))
        return false;
    Builds.Add(CompletedStep);
    SaveSession();
    bBuilt = true;
    ForceNetUpdate();
    return true;
}

void APlanetAtlas::Tick(float Dt)
{
    Super::Tick(Dt);
    if (HasAuthority() && GetWorld()->GetNumPlayerControllers() == 0)
        return;
    Accumulator += Dt;
    if (Accumulator < 1.f)
        return;
    Accumulator -= 1.f;
    if (HasAuthority())
        ++CompletedStep;
    AdvanceModel();
    if (HasAuthority())
        SaveSession();
    if (HasAuthority() && Site >= 0)
        bBuilt = Model->cells[Site].bridge;
    if (GetNetMode()!=NM_DedicatedServer)
        DrawSurface();
}

UPlanetAction::UPlanetAction()
{
    PrimaryComponentTick.bCanEverTick = true;
}

void UPlanetAction::TickComponent(float Dt,ELevelTick Type,FActorComponentTickFunction* Fn)
{
    Super::TickComponent(Dt,Type,Fn);
    auto* Horse = Cast<AHorseRunner>(GetOwner());
    if (Horse && Horse->IsLocallyControlled())
        if (auto* PC = Cast<APlayerController>(Horse->GetController()))
            if (PC->WasInputKeyJustPressed(EKeys::B))
                ServerBuild();
}

void UPlanetAction::ServerBuild_Implementation()
{
    TActorIterator<APlanetAtlas> Atlas(GetWorld());
    ClientResult(Atlas && Atlas->Build());
}

void UPlanetAction::ClientResult_Implementation(bool Accepted)
{
    ++Replies;
    AcceptedCount += Accepted ? 1 : 0;
    if (GEngine)
        GEngine->AddOnScreenDebugMessage(-1,3,FColor::Yellow,Accepted ? TEXT("Bridge marked on globe") : TEXT("No open bridge site"));
}

void UPlanetProbe::Drive(AHorseRunner& Self,float)
{
    auto* Action = Self.FindComponentByClass<UPlanetAction>();
    TActorIterator<APlanetAtlas> Atlas(GetWorld());
    if (!Action || !Atlas || Atlas->Site == INDEX_NONE)
        return;
    if (!bSent)
    {
        bSent = true;
        Action->ServerBuild();
        Action->ServerBuild();
    }
    if (!bChecked && Action->Replies==2 && Atlas->bBuilt)
    {
        if (Elapsed < 1.5f)
            return;
        bChecked = true;
        if (FParse::Param(FCommandLine::Get(), TEXT("PlanetShot")))
            FScreenshotRequest::RequestScreenshot(false);
        if (Action->AcceptedCount>1)
            Fail(TEXT("duplicate accepted"));
        else
            Pass(FString::Printf(TEXT("shared bridge at %d, accepted %d of two attempts"), Atlas->Site, Action->AcceptedCount));
    }
}

void APlanetAtlas::AdvanceModel()
{
    // The bridge has no effect on global fluxes. Only the authority applies
    // edits and damage. Clients replay the deterministic physical steps.
    const int32 Limit = HasAuthority() ? CompletedStep : FMath::Min(CompletedStep, Model->step + 32);
    while (Model->step < Limit)
    {
        planet::advanceAtlasStep(*Model, Site);
    }
}
