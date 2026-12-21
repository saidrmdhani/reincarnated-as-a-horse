#include "Features/PaddockMouth/PaddockRules.h"
#include "Features/PaddockMouth/PaddockMouth.h"
#include "Features/PaddockToys/PaddockToys.h"
#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Pasture.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPaddockBiteTest, "HorseGame.Paddock.Mouth.Reach",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPaddockBiteTest::RunTest(const FString&)
{
    for (int Angle = 0; Angle < 360; Angle += 15)
    {
        const FVector Heading = FRotator(0, Angle, 0).Vector();
        const FVector Nose = Paddock::Mouth(FVector::ZeroVector, Heading);
        TestTrue(TEXT("hay below the nose"), Paddock::Reachable(Nose - FVector(0, 0, 72), Heading));
        TestFalse(TEXT("behind the rider"), Paddock::Reachable(-Nose, Heading));
        TestFalse(TEXT("out of reach"), Paddock::Reachable(Nose * 2, Heading));
        TestFalse(TEXT("too high"), Paddock::Reachable(Nose + FVector(0, 0, 160), Heading));
        TestFalse(TEXT("outside aim cone"), Paddock::Reachable(Nose.RotateAngleAxis(55, FVector::UpVector), Heading));
    }
    return true;
}

namespace
{
struct FGripWorld
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    AHorseRunner* Rider = World->SpawnActor<AHorseRunner>(FVector::ZeroVector, FRotator::ZeroRotator);
    AHorseRunner* OwnerA = World->SpawnActor<AHorseRunner>(FVector(-500, 500, 0), FRotator::ZeroRotator);
    AHorseRunner* OwnerB = World->SpawnActor<AHorseRunner>(FVector(-500, -500, 0), FRotator::ZeroRotator);
    APaddockToy* Near = World->SpawnActor<APaddockToy>(FVector(200, 30, 0), FRotator::ZeroRotator);
    APaddockToy* Far = World->SpawnActor<APaddockToy>(FVector(240, -60, 0), FRotator::ZeroRotator);
    UPaddockMouth* Mouth = NewObject<UPaddockMouth>(Rider);

    FGripWorld() { Mouth->RegisterComponent(); }
    ~FGripWorld() { World->DestroyWorld(false); }

    void BlockNear()
    {
        auto* Wall = NewObject<UBoxComponent>(World->GetWorldSettings());
        Wall->InitBoxExtent(FVector(8, 8, 40));
        Wall->SetWorldLocation(FVector(100, 15, 0));
        Wall->SetCollisionProfileName(TEXT("BlockAll"));
        Wall->RegisterComponent();
    }

    bool Blocked(APaddockToy* Toy) const
    {
        FCollisionQueryParams Query(SCENE_QUERY_STAT(TestPaddockBite), false, Rider);
        Query.AddIgnoredActor(Toy);
        return World->SweepTestByChannel(Rider->GetActorLocation(), Toy->GripPoint(0), FQuat::Identity,
                                         ECC_Pawn, FCollisionShape::MakeSphere(6), Query);
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPaddockGripSelectionTest, "HorseGame.Paddock.Mouth.GripSelection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPaddockGripSelectionTest::RunTest(const FString&)
{
    {
        FGripWorld Scene;
        TestFalse(TEXT("The near path is initially clear"), Scene.Blocked(Scene.Near));
        TestFalse(TEXT("The far path is initially clear"), Scene.Blocked(Scene.Far));
        Scene.Mouth->Bite();
        TestTrue(TEXT("The closest free grip is preferred"), Scene.Mouth->Held() == Scene.Near);
    }
    {
        FGripWorld Scene;
        TestTrue(TEXT("A friend claims the near grip"), Scene.Near->TakeGrip(0, Scene.OwnerA));
        Scene.Mouth->Bite();
        TestTrue(TEXT("An occupied near grip does not hide a free grip"), Scene.Mouth->Held() == Scene.Far);
        TestTrue(TEXT("The friend's claim is not replaced"), Scene.Near->Holder(0) == Scene.OwnerA);
    }
    {
        FGripWorld Scene;
        Scene.BlockNear();
        TestTrue(TEXT("The near grip is actually occluded"), Scene.Blocked(Scene.Near));
        TestFalse(TEXT("The alternative is actually visible"), Scene.Blocked(Scene.Far));
        Scene.Mouth->Bite();
        TestTrue(TEXT("A blocked near grip does not hide a clear grip"), Scene.Mouth->Held() == Scene.Far);
        TestNull(TEXT("The blocked grip was not taken"), Scene.Near->Holder(0));
    }
    {
        FGripWorld Scene;
        TestTrue(TEXT("Near grip claimed"), Scene.Near->TakeGrip(0, Scene.OwnerA));
        TestTrue(TEXT("Far grip claimed"), Scene.Far->TakeGrip(0, Scene.OwnerB));
        Scene.Mouth->Bite();
        TestNull(TEXT("All occupied grips reject the bite"), Scene.Mouth->Held());
        TestEqual(TEXT("All occupied grips give the nearest useful reason"), Scene.Mouth->Message, FString(TEXT("That grip is taken.")));
        TestTrue(TEXT("Both original claims survive"), Scene.Near->Holder(0) == Scene.OwnerA && Scene.Far->Holder(0) == Scene.OwnerB);
    }
    {
        FGripWorld Scene;
        Scene.BlockNear();
        TestTrue(TEXT("Far grip claimed"), Scene.Far->TakeGrip(0, Scene.OwnerB));
        Scene.Mouth->Bite();
        TestNull(TEXT("No blocked or occupied grip is taken"), Scene.Mouth->Held());
        TestEqual(TEXT("The nearest blocked grip supplies the refusal"), Scene.Mouth->Message, FString(TEXT("Something is in the way.")));
        TestTrue(TEXT("The far claim survives"), Scene.Far->Holder(0) == Scene.OwnerB);
    }
    {
        FGripWorld Scene;
        Scene.Near->SetActorLocation(FVector(900, 30, 0));
        Scene.Far->SetActorLocation(FVector(900, -60, 0));
        Scene.Mouth->Bite();
        TestNull(TEXT("Out-of-reach grips are not taken"), Scene.Mouth->Held());
        TestEqual(TEXT("No reachable grips give the distance hint"), Scene.Mouth->Message,
                  FString(TEXT("Bring your nose closer to a grip.")));
    }
    return true;
}
#endif
