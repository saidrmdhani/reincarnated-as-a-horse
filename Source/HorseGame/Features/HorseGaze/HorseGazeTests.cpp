#include "Features/HorseGaze/HorseGaze.h"
#include "Features/RideNaqeeb/RideNaqeeb.h"
#include "Foundation/LowPolyMesh.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include <limits>

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHorseGazeRules, "HorseGame.HorseGaze.Rules",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FHorseGazeRules::RunTest(const FString& Parameters)
{
    TestNull(TEXT("An ordinary look"), UHorseGaze::Refusal(40, -10));
    TestNull(TEXT("An extreme look is clamped, not refused"), UHorseGaze::Refusal(170, -90));
    const float NotANumber = std::numeric_limits<float>::quiet_NaN();
    TestNotNull(TEXT("Not a direction"), UHorseGaze::Refusal(NotANumber, 0));
    TestNotNull(TEXT("Not a direction either"), UHorseGaze::Refusal(0, std::numeric_limits<float>::infinity()));

    const FHorseGazeAim Far = FHorseGazeAim::From({170, -90});
    TestEqual(TEXT("Yaw stops at the arc"), int32(Far.Yaw), int32(horsegaze::kMaxYaw));
    TestEqual(TEXT("Pitch stops at the arc"), int32(Far.Pitch), int32(horsegaze::kMinPitch));
    const FHorseGazeAim Left = FHorseGazeAim::From({-500, 500});
    TestEqual(TEXT("Left stops at the arc"), int32(Left.Yaw), -int32(horsegaze::kMaxYaw));
    TestEqual(TEXT("Up stops at the arc"), int32(Left.Pitch), int32(horsegaze::kMaxPitch));
    TestTrue(TEXT("Not a direction is straight ahead"), FHorseGazeAim::From({NotANumber, 3}) == FHorseGazeAim());
    TestEqual(TEXT("Whole degrees"), int32(FHorseGazeAim::From({12.6, 0}).Yaw), 13);
    TestTrue(TEXT("The arc fits the wire"), horsegaze::kMaxYaw <= 127 && -horsegaze::kMinPitch <= 128);
    TestTrue(TEXT("The rider sends often enough to follow a sweep"), UHorseGaze::SendInterval <= .1f);
    auto* Gaze = NewObject<UHorseGaze>();
    Gaze->bHeld = Gaze->bOwned = Gaze->Sent.waiting = true;
    Gaze->LastSent = FHorseGazeAim::From({40, 0});
    Gaze->UpdateIntent({});
    FHorseGazeInput Press;
    Press.bHold = true;
    Gaze->UpdateIntent(Press);
    TestEqual(TEXT("Re-press preserves the last transmitted yaw"), int32(Gaze->LastSent.Yaw), 40);
    TestTrue(TEXT("Neutral is still due"), FHorseGazeAim::From(Gaze->Intent) != Gaze->LastSent);

    // A final request can be dropped by the server's rate limit even though its RPC is reliable.
    // Exercise the scheduler used by Steer and its OnRep acknowledgment path without a network.
    auto* Retry = NewObject<UHorseGaze>();
    Retry->Aim = FHorseGazeAim::From({45, 0});
    FHorseGazeAim Wanted;
    TestFalse(TEXT("An idle rider leaves a server hold alone"), Retry->PrepareRequest({}, 2.f, Wanted));
    Retry->FinishRelease(Wanted);
    TestEqual(TEXT("The idle target remains the server hold"), Retry->Target().yaw, 45.);

    FHorseGazeInput Look;
    Look.bHold = true;
    Look.Mouse.X = 10;
    TestTrue(TEXT("Moving the look sends it"), Retry->PrepareRequest(Look, .1f, Wanted));
    TestEqual(TEXT("The held look starts at the server hold"), int32(Wanted.Yaw), 65);
    Retry->Aim = Wanted;
    Retry->Aim.Seq = Retry->Sent.number;
    Retry->OnRep_Aim();
    TestTrue(TEXT("Release sends neutral"), Retry->PrepareRequest({}, .1f, Wanted));
    const uint8 DroppedSeq = Retry->Sent.number;
    Retry->FinishRelease(Wanted);
    TestTrue(TEXT("A release remains owned until acknowledged"), Retry->bOwned && Retry->Sent.waiting);
    TestFalse(TEXT("No premature retry"), Retry->PrepareRequest({}, .5f, Wanted));
    TestFalse(TEXT("No retry before the full timeout"), Retry->PrepareRequest({}, .49f, Wanted));
    TestTrue(TEXT("A dropped release is retried"), Retry->PrepareRequest({}, .02f, Wanted));
    TestEqual(TEXT("A retry of the same look keeps its sequence"), int32(Retry->Sent.number), int32(DroppedSeq));
    TestEqual(TEXT("Retry still sends neutral"), int32(Wanted.Yaw), 0);
    Retry->Aim.Seq = uint8(DroppedSeq - 1);
    Retry->OnRep_Aim();
    TestTrue(TEXT("The answer to an earlier look does not acknowledge the retry"), Retry->Sent.waiting);
    // The first request was only slow: its answer arrives after the retry has gone.
    Retry->Aim = Wanted;
    Retry->Aim.Seq = DroppedSeq;
    Retry->OnRep_Aim();
    Retry->FinishRelease(Wanted);
    TestFalse(TEXT("Acknowledged release relinquishes the look"), Retry->bOwned || Retry->Sent.waiting);
    TestFalse(TEXT("Acknowledged release does not retry"), Retry->PrepareRequest({}, 2.f, Wanted));

    Look.Mouse.X = 10;
    TestTrue(TEXT("A new look sends immediately"), Retry->PrepareRequest(Look, .1f, Wanted));
    TestFalse(TEXT("New input still respects the send interval"), Retry->PrepareRequest(Look, .01f, Wanted));
    Look.Mouse = FVector2D::ZeroVector;
    TestTrue(TEXT("The latest look replaces the older pending request"), Retry->PrepareRequest(Look, .1f, Wanted));
    TestEqual(TEXT("The latest look is sent"), int32(Wanted.Yaw), 40);
    TestEqual(TEXT("A changed look has a new sequence"), int32(Retry->Sent.number), int32(uint8(DroppedSeq + 2)));
    Retry->ClearLocalControl();
    TestFalse(TEXT("Losing control discards pending retries"), Retry->bHeld || Retry->bOwned || Retry->Sent.waiting);
    TestFalse(TEXT("A former rider cannot resend on the next idle frame"), Retry->PrepareRequest({}, 2.f, Wanted));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHorseGazeRig, "HorseGame.HorseGaze.Rig",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FHorseGazeRig::RunTest(const FString& Parameters)
{
    const auto* Ride = GetDefault<URideNaqeebFeature>();
    for (const USkeletalMesh* Model : {Ride->Model.Get(), Ride->ClassicModel.Get()})
    {
        if (!TestNotNull(TEXT("Naqeeb model"), Model))
            continue;
        horsegaze::Poser Poser;
        if (!TestTrue(*FString::Printf(TEXT("%s has a neck, poll, head and ears"), *Model->GetName()),
                      Poser.setup(UNaqeebMesh::RestJoints(*Model))))
            continue;
        horsegaze::Follow Follow;
        TestTrue(TEXT("Nothing posed at rest"), Poser.pose(Follow).empty());
        Follow.snap({60, 10});
        const auto Turns = Poser.pose(Follow);
        TestEqual(TEXT("Neck, poll, head and two ears"), int32(Turns.size()), 5);
        // Whole turn of the head: the neck's, then the poll's, then its own.
        lowpoly::Quat Whole;
        for (int32 I = 0; I < 3; ++I)
            Whole = Turns[I].turn * Whole;
        const FVector Muzzle = LowPolyMesh::ToUnreal(Whole).RotateVector(FVector(-1, 0, 0));
        // Component space faces -X; the horse's right is -Y there.
        TestEqual(TEXT("Head looks 60 degrees right"), FMath::RadiansToDegrees(FMath::Atan2(-Muzzle.Y, -Muzzle.X)), 60.0, .5);
        TestEqual(TEXT("Head looks 10 degrees up"), FMath::RadiansToDegrees(FMath::Asin(Muzzle.Z)), 10.0, .5);
        for (const lowpoly::BoneTurn& Turn : Turns)
        {
            const FName Bone = Model->GetRefSkeleton().GetBoneName(Turn.joint);
            TestTrue(*FString::Printf(TEXT("%s is a head bone"), *Bone.ToString()),
                     Bone == TEXT("Neck") || Bone == TEXT("Poll") || Bone == TEXT("Head") || Bone == TEXT("Ear_L") || Bone == TEXT("Ear_R"));
            TestEqual(TEXT("The gait keeps playing"), Turn.still, 0.0);
        }
    }
    return true;
}
#endif
