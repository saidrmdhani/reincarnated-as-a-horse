#include "Features/MeadowReview/MeadowReviewProbe.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/BiomeRecipes/BiomeRecipesActor.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/MeadowReview/MeadowReviewFeature.h"
#include "GameFramework/PlayerState.h"
#include "Misc/CommandLine.h"
#include "Pasture.h"

namespace
{
FString ReviewSolids(const UWorld* World)
{
    const ABiomeRecipes* Biome = ABiomeRecipes::Find(World);
    return Biome ? FString::Printf(TEXT("%d solids match the server (%016llx)"), Biome->SolidCount(), (unsigned long long)Biome->SolidDigest())
                 : FString(TEXT("bare field, no biome"));
}

constexpr int32 ReviewRiders = 4;
constexpr double ReviewLane = 60;       // Right of the direction of travel, so riders meeting head on pass.
constexpr double ReviewReach = 150;     // A waypoint counts as reached within this distance.
constexpr double ReviewHill = 600;      // A peer within this distance of the hill top is on the hill.
constexpr double ReviewClosePass = 400; // Centre to centre.

TArray<AHorseRunner*> ReviewHorses(UWorld* World)
{
    TArray<AHorseRunner*> Out;
    for (TActorIterator<AHorseRunner> It(World); It; ++It)
        Out.Add(*It);
    return Out;
}

} // namespace

bool UMeadowReviewProbe::SceneReady(FString& Why) const
{
    const AGenerationField* Field = AGenerationField::Find(GetWorld());
    if (!Field || !Field->IsBuilt())
        return Why = TEXT("the review field has not been built; list MeadowReview on every process"), false;
    if (Field->Definition().layout.originX != review::field().layout.originX || Field->Definition().seed != review::kSeed)
        return Why = TEXT("the field is not the review field; drop GenerationField from -PastureFeatures"), false;
    if (MeadowReviewArt::FromCommandLine(FCommandLine::Get()).bBare)
        return true; // The profile comparison: no biome to check.
    const ABiomeRecipes* Biome = ABiomeRecipes::Find(GetWorld());
    if (!Biome || !Biome->IsBuilt())
        return Why = TEXT("the review biome has not been built; list MeadowReview on every process"), false;
    if (Biome->AuthorityDigest() == 0)
        return Why = TEXT("the server's solid digest never arrived"), false;
    if (Biome->AuthorityDigest() != Biome->SolidDigest())
    {
        Why = FString::Printf(TEXT("solids differ from the server: %016llx here, %016llx there"), (unsigned long long)Biome->SolidDigest(),
                              (unsigned long long)Biome->AuthorityDigest());
        return false;
    }
    return true;
}

void UMeadowReviewProbe::CheckRejoin(AHorseRunner& Self)
{
    FString Why;
    if (!SceneReady(Why))
    {
        if (Elapsed > 30)
            Fail(Why);
        return;
    }
    if (Elapsed < 5)
        return; // Let every horse already in the world replicate.
    const TArray<AHorseRunner*> Horses = ReviewHorses(GetWorld());
    TSet<int32> Players;
    int32 Unowned = 0;
    for (const AHorseRunner* Horse : Horses)
        if (const APlayerState* State = Horse->GetPlayerState())
            Players.Add(State->GetPlayerId());
        else
            ++Unowned;
    if (Horses.Num() == ReviewRiders && Players.Num() == ReviewRiders && Unowned == 0)
        Pass(FString::Printf(TEXT("rejoined beside %d horses, one per player, no duplicate; %s"), Horses.Num() - 1, *ReviewSolids(GetWorld())));
    else if (Elapsed > 20)
        Fail(FString::Printf(TEXT("after rejoining: %d horses for %d players, %d without a player"), Horses.Num(), Players.Num(), Unowned));
}

void UMeadowReviewProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    if (bFinished)
        return;
    if (MeadowReviewArt::FromCommandLine(FCommandLine::Get()).bLate)
        return CheckRejoin(Self);
    FString Why;
    if (!SceneReady(Why))
    {
        if (Elapsed > 30)
            Fail(Why);
        return;
    }
    const TArray<AHorseRunner*> Horses = ReviewHorses(GetWorld());
    if (Role < 0)
    {
        if (Horses.Num() < ReviewRiders)
        {
            if (Elapsed > 60)
                Fail(FString::Printf(TEXT("only %d of %d riders joined"), Horses.Num(), ReviewRiders));
            return;
        }
        TArray<int32> Ids;
        for (const AHorseRunner* Horse : Horses)
            if (const APlayerState* State = Horse->GetPlayerState())
                Ids.Add(State->GetPlayerId());
        const APlayerState* Mine = Self.GetPlayerState();
        if (Ids.Num() < ReviewRiders || !Mine)
            return;
        Ids.Sort();
        Role = Ids.IndexOfByKey(Mine->GetPlayerId());
        Wait = Role >= 2 ? 3.f : 0.f; // The second pair follows the first.
        UE_LOG(LogTemp, Display, TEXT("MeadowReviewProbe: role %d rides the route %s from (%.0f, %.0f)"), Role,
               Role % 2 ? TEXT("backward") : TEXT("forward"), Self.GetActorLocation().X, Self.GetActorLocation().Y);
    }
    if (Horses.Num() != ReviewRiders)
        return Fail(FString::Printf(TEXT("%d horses in the world during the ride, expected %d"), Horses.Num(), ReviewRiders));

    if (!bRouteDone)
    {
        if ((Wait -= DeltaTime) > 0)
            return;
        const std::vector<review::Waypoint> Leg = review::leg(size_t(Role));
        const review::Waypoint& Target = Leg[size_t(Next)];
        const FVector At = Self.GetActorLocation();
        // Aim at the waypoint, shifted right of the direction of travel by one lane.
        const FVector2D From = Next > 0 ? FVector2D(Leg[size_t(Next - 1)].x, Leg[size_t(Next - 1)].y) : FVector2D(At.X, At.Y);
        const FVector2D Along = (FVector2D(Target.x, Target.y) - From).GetSafeNormal();
        const FVector2D Goal = FVector2D(Target.x, Target.y) + FVector2D(-Along.Y, Along.X) * ReviewLane;
        const FVector2D ToGoal = Goal - FVector2D(At.X, At.Y);
        if (uint8(Target.gait) != Gait)
        {
            Gait = uint8(Target.gait);
            Self.RequestGait(EHorseGait(Gait));
        }
        if (ToGoal.Size() < ReviewReach)
        {
            UE_LOG(LogTemp, Display, TEXT("MeadowReviewProbe: role %d reached %s after %.1f s"), Role, UTF8_TO_TCHAR(Target.name), Elapsed);
            Progress.reset();
            if (++Next >= int32(Leg.size()))
                bRouteDone = true;
            return;
        }
        Self.AddMovementInput(FVector(ToGoal.X, ToGoal.Y, 0).GetSafeNormal());
        // A horse snagged on anything stops getting closer.
        if (!Progress.update(ToGoal.Size(), DeltaTime))
            Fail(FString::Printf(TEXT("role %d stuck at (%.0f, %.0f) on the way to %s"), Role, At.X, At.Y, UTF8_TO_TCHAR(Target.name)));
        else if (Elapsed > 150)
            Fail(FString::Printf(TEXT("role %d still riding to %s after %.0f s"), Role, UTF8_TO_TCHAR(Target.name), Elapsed));
        return;
    }

    // Done riding: wait for the watchers on this client to have seen every peer on the hill.
    int32 OnHill = 0;
    double Nearest = TNumericLimits<double>::Max();
    for (AHorseRunner* Peer : Horses)
        if (Peer != &Self)
            if (const auto* Watcher = Peer->FindComponentByClass<UMeadowReviewProbe>())
            {
                OnHill += Watcher->SawOnHill();
                Nearest = FMath::Min(Nearest, Watcher->Closest());
            }
    if (OnHill == ReviewRiders - 1 && Nearest < ReviewClosePass)
    {
        bFinished = true;
        Pass(FString::Printf(TEXT("role %d rode the review route, saw all %d peers on the hill, closest pass %.0f cm; %d horses, %s"), Role, OnHill,
                             Nearest, Horses.Num(), *ReviewSolids(GetWorld())));
    }
    else if (Elapsed > 170)
        Fail(FString::Printf(TEXT("role %d saw %d of %d peers on the hill, closest pass %.0f cm"), Role, OnHill, ReviewRiders - 1, Nearest));
}

void UMeadowReviewProbe::Watch(AHorseRunner& Peer, float DeltaTime)
{
    const review::Point Top = review::hillTop(review::field());
    const FVector At = Peer.GetActorLocation();
    bSawOnHill |= FVector2D::Distance(FVector2D(At.X, At.Y), FVector2D(Top.x, Top.y)) < ReviewHill;
    // A pass counts only with both horses moving at a trot or faster, not standing at neighbouring starts.
    const double Moving = 0.8 * AHorseRunner::GaitSpeed(EHorseGait::Trot);
    if (Peer.GetVelocity().Size2D() < Moving)
        return;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        if (It->IsLocallyControlled() && It->GetVelocity().Size2D() >= Moving)
            ClosestToLocal = FMath::Min(ClosestToLocal, FVector2D::Distance(FVector2D(At.X, At.Y), FVector2D(It->GetActorLocation().X, It->GetActorLocation().Y)));
}
