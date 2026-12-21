#include "Features/PaddockFlop/PaddockFlopProbe.h"
#include "Features/PaddockFlop/PaddockFlop.h"
#include "Features/PaddockMouth/PaddockMouth.h"
#include "EngineUtils.h"
#include "Pasture.h"

void UPaddockFlopProbe::Drive(AHorseRunner& Self, float DeltaTime)
{
    if (Phase == 6)
        return;
    if (Elapsed > 28)
        return Fail(FString::Printf(TEXT("recovery stalled at phase %d"), Phase));
    auto* Body = Self.FindComponentByClass<UPaddockFlop>();
    auto* Mouth = Self.FindComponentByClass<UPaddockMouth>();
    UPaddockFlop* Friend = nullptr;
    for (TActorIterator<AHorseRunner> It(GetWorld()); It; ++It)
        if (*It != &Self)
            Friend = It->FindComponentByClass<UPaddockFlop>();
    if (!Body || !Mouth || !Friend)
        return;
    const auto Advance = [this] { ++Phase; Since = Elapsed; };
    const float Age = Elapsed - Since;
    switch (Phase)
    {
    case 0:
        if (Age > .75f)
        {
            Body->RequestOffer();
            Advance();
        }
        break;
    case 1:
        if (Age > .7f && Body->IsOffered() && Friend->IsOffered())
            Advance();
        break;
    case 2:
        if (Age > .6f)
        {
            Mouth->LetGo();
            Body->RequestLaunch(); // The immediate re-grab window must reject this.
            Advance();
        }
        break;
    case 3:
        if (Body->IsLaunchReady() || !Body->IsDown())
            return Fail(TEXT("release did not leave the rider safely limp"));
        if (Age > 1.4f && !Body->IsOffered() && !Body->Holder())
        {
            Body->RequestLaunch();
            Advance();
        }
        break;
    case 4:
        if (Age > .8f && Body->IsLaunchReady())
        {
            Body->RequestFlop();
            Advance();
            Start = Self.GetActorLocation();
        }
        break;
    case 5:
        if (Body->IsDown())
            return;
        Self.AddMovementInput(FVector::ForwardVector);
        if (!Friend->IsDown() && Self.GetActorLocation().X > Start.X + 55)
        {
            Advance();
            Pass(TEXT("both offered, revoked, refused immediate re-entry, braced and stood up with locomotion"));
        }
        break;
    }
}
