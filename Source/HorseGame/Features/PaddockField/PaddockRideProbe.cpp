#include "Features/PaddockField/PaddockRideProbe.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/BiomeRecipes/BiomeRecipesActor.h"
#include "Features/GenerationField/GenerationField.h"
#include "Features/MeadowReview/MeadowReview.h"
#include "GameFramework/PlayerState.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Pasture.h"

void UPaddockRideProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    if (bReturned)
        return;
    const auto* Ground = AGenerationField::Find(GetWorld());
    const bool bBare = FParse::Param(FCommandLine::Get(), TEXT("PaddockBare"));
    const auto* Cover = ABiomeRecipes::Find(GetWorld());
    if (!Ground || !Ground->IsBuilt() || (!bBare && (!Cover || !Cover->IsBuilt() || !Cover->AuthorityDigest())))
        return;
    if (bBare ? Cover != nullptr : Cover->AuthorityDigest() != Cover->SolidDigest())
        return Fail(TEXT("client cover differs from server"));
    const bool bPair = FParse::Param(FCommandLine::Get(), TEXT("PaddockPair"));
    const bool bLate = FParse::Param(FCommandLine::Get(), TEXT("PaddockLate"));
    const int32 Count = bPair ? 2 : 4;
    TArray<int32> Ids;
    bool bGaitsMatch = true;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
    {
        const auto* Rider = It->GetPlayerState();
        if (!Rider)
            return;
        const int32 Id = Rider->GetPlayerId();
        if (Ids.Contains(Id))
            return Fail(TEXT("duplicate player identity"));
        Ids.Add(Id);
        bGaitsMatch &= It->Gait == EHorseGait::Gallop;
    }
    if (Ids.Num() != Count || !Self.GetPlayerState())
        return;
    Ids.Sort();
    const int32 Mine = Self.GetPlayerState()->GetPlayerId();
    if (Original.IsEmpty())
    {
        Original = Ids;
        if (FParse::Param(FCommandLine::Get(), TEXT("PaddockFail")))
            return Fail(TEXT("injected rider rejection"));
    }
    const int32 Lane = Original.IndexOfByKey(Mine);
    if (Lane == INDEX_NONE)
        return Fail(TEXT("owner missing from roster"));
    Moving += DeltaTime;
    Self.RequestGait(Moving < .5f ? EHorseGait::Walk : EHorseGait::Gallop);
    // Alternate quiet straight lanes with the crest and return leg of the reference route.
    static const auto Route = review::route();
    const bool bHill = !FParse::Param(FCommandLine::Get(), TEXT("PaddockFlat"));
    const auto& Waypoint = Route[(Leg % 5) + 1];
    const FVector At = Self.GetActorLocation();
    const FVector Goal = bHill ? FVector(Waypoint.x, Waypoint.y + (Lane - 1.5) * 132, 0)
                               : FVector(Leg % 2 ? -2600 : 1100, 350 + Lane * 240, 0);
    if (FVector::Dist2D(At, Goal) < 260)
        ++Leg;
    Self.AddMovementInput((Goal - At).GetSafeNormal2D());
    if (Moving > 1.0f && Moving < 1.25f)
        Self.Jump();
    else
        Self.StopJumping();
    bJumped |= Self.GetVelocity().Z > 180;
    if (!bGaitsMatch || !bJumped || Moving < 1.5f)
        return;
    const bool bNewGroup = bLate || Original != Ids;
    if (bReportedGroup && !bNewGroup)
        return;
    if (!bNewGroup && Self.GetVelocity().Size2D() < 100)
        return;
    const FString Roster = FString::JoinBy(Ids, TEXT(","), [](int32 Id){ return FString::FromInt(Id); });
    const FString Report = FString::Printf(TEXT("id=%d roster=%s seed=%u ground=%016llx solids=%016llx"), Mine, *Roster,
        uint32(Ground->Definition().seed), (unsigned long long)Ground->Checksum(),
        (unsigned long long)(Cover ? Cover->SolidDigest() : 0));
    UE_LOG(LogTemp, Display, TEXT("PaddockRide %s %s"), bNewGroup ? TEXT("return") : TEXT("moving"), *Report);
    bReportedGroup = true;
    if (bNewGroup || bPair)
    {
        bReturned = true;
        Pass(Report);
    }
}
