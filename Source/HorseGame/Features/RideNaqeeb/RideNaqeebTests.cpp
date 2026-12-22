#include "Features/RideNaqeeb/RideNaqeeb.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "Features/RideNaqeeb/Mane.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNaqeebAssets, "HorseGame.RideNaqeeb.Assets",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FNaqeebAssets::RunTest(const FString& Parameters)
{
    const auto* Feature = GetDefault<URideNaqeebFeature>();
    const auto* Model = Feature->Model.Get();
    if (!TestNotNull(TEXT("Naqeeb"), Model) || !TestEqual(TEXT("Clips"), Feature->Clips.Num(), 5))
        return false;
    TestEqual(TEXT("Bones"), Model->GetRefSkeleton().GetNum(), 44);
    TestEqual(TEXT("Materials"), Model->GetMaterials().Num(), 6);
    TestTrue(TEXT("Bay has vertex colours"), Model->GetHasVertexColors());
    for (const FSkeletalMaterial& Slot : Model->GetMaterials())
    {
        const FString Label = FString::Printf(TEXT("Bay pigment on %s"), *Slot.MaterialSlotName.ToString());
        TestTrue(Label, Slot.MaterialInterface && Slot.MaterialInterface->GetFName() == TEXT("BayPigment"));
    }
    const int32 Frames[] = {30, 20, 18, 15, 35};
    for (int32 I = 0; I < 5; ++I)
    {
        const auto* Clip = Feature->Clips[I].Get();
        if (!TestNotNull(TEXT("Animation"), Clip))
            continue;
        TestTrue(*Clip->GetName(), Clip->GetSkeleton() == Model->GetSkeleton());
        TestTrue(*Clip->GetName(), FMath::IsNearlyEqual(Clip->GetPlayLength(), Frames[I] / 30.f));
    }
    return true;
}

// The rules for his body name his bones and place them. The mesh has to agree.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNaqeebRig, "HorseGame.RideNaqeeb.Rig",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FNaqeebRig::RunTest(const FString& Parameters)
{
    const auto* Model = GetDefault<URideNaqeebFeature>()->Model.Get();
    if (!TestNotNull(TEXT("Naqeeb"), Model))
        return false;
    const std::vector<lowpoly::Joint> Joints = UNaqeebMesh::RestJoints(*Model);
    auto Find = [&](const char* Name) {
        const auto It = std::find_if(Joints.begin(), Joints.end(), [&](const lowpoly::Joint& J) { return J.name == Name; });
        return It == Joints.end() ? INDEX_NONE : static_cast<int32>(It - Joints.begin());
    };
    auto Check = [&](const char* Name, const lowpoly::Vec& At, const char* Parent) {
        const int32 I = Find(Name);
        if (!TestTrue(FString::Printf(TEXT("%hs is in the mesh"), Name), I != INDEX_NONE))
            return;
        const lowpoly::Vec Off = Joints[I].at - At;
        TestTrue(FString::Printf(TEXT("%hs is where the rules put it, off by %.2f cm"), Name, length(Off)), length(Off) < .1);
        if (Parent)
            TestEqual(FString::Printf(TEXT("%hs's parent"), Name), Joints[I].parent, Find(Parent));
    };
    const ride::Pose Rest = ride::restPose();
    for (int32 I = 0; I < ride::kBones; ++I)
        Check(ride::kName[I], Rest.at[I], ride::kParent[I] < 0 ? nullptr : ride::kName[ride::kParent[I]]);
    for (const ride::Lock& Lock : ride::kMane)
        Check(Lock.name, Lock.root, nullptr);
    return true;
}
#endif
