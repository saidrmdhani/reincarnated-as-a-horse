#include "Features/PaddockMouth/PaddockControls.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPaddockControlsTest, "HorseGame.Paddock.Controls",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPaddockControlsTest::RunTest(const FString&)
{
    using namespace PaddockControls;
    FMapping Keys;
    TestTrue(TEXT("Default controls are valid"), Keys.Valid());
    TestEqual(TEXT("Movement key stays reserved"), Keys.TrySet(EAction::Release, EKeys::W), EBindResult::Reserved);
    TestEqual(TEXT("Menu cannot be rebound"), Keys.TrySet(EAction::Release, EKeys::Escape), EBindResult::Reserved);
    TestEqual(TEXT("Fullscreen shortcut stays reserved"), Keys.TrySet(EAction::Release, EKeys::F11), EBindResult::Reserved);
    TestEqual(TEXT("The general call key cannot be assigned to recovery"), Keys.TrySet(EAction::Release, EKeys::N), EBindResult::Reserved);
    TestEqual(TEXT("Controller keys cannot be assigned as keyboard keys"), Keys.TrySet(EAction::Release, EKeys::Gamepad_FaceButton_Left), EBindResult::Reserved);
    TestEqual(TEXT("Two actions cannot share a key"), Keys.TrySet(EAction::Release, Keys.Get(EAction::Bite)), EBindResult::InUse);
    TestEqual(TEXT("Rejected edits preserve the release key"), Keys.Get(EAction::Release), EKeys::X);
    TestEqual(TEXT("An unused key can replace release"), Keys.TrySet(EAction::Release, EKeys::M), EBindResult::Saved);
    TestEqual(TEXT("The old key can then be reused"), Keys.TrySet(EAction::Bite, EKeys::X), EBindResult::Saved);
    TestTrue(TEXT("Swapped controls remain valid"), Keys.Valid());
    Keys.Keys[int32(EAction::Guide)] = EKeys::M;
    TestFalse(TEXT("A damaged file with duplicate keys is rejected"), Keys.Valid());

    // A rider who saved Release on Z before Act Natural existed.
    FMapping Old;
    bool Known[Count];
    for (int32 I = 0; I < Count; ++I)
        Known[I] = I != int32(EAction::ActNatural);
    Old.Keys[int32(EAction::Release)] = EKeys::Z;
    Old.FillMissing(Known);
    TestTrue(TEXT("Older saved keys stay valid when an action is added"), Old.Valid());
    TestEqual(TEXT("The rider keeps the key they chose"), Old.Get(EAction::Release), EKeys::Z);
    TestTrue(TEXT("The new action moves instead"), Old.Get(EAction::ActNatural) != EKeys::Z);
    TestTrue(TEXT("It never lands on a key another feature reads"), Old.Get(EAction::ActNatural) != EKeys::M);
    FMapping Fresh;
    Fresh.FillMissing(Known);
    TestEqual(TEXT("The new action keeps its default when it is free"), Fresh.Get(EAction::ActNatural), EKeys::Z);
    Old.Keys[int32(EAction::Bite)] = EKeys::Z;
    Old.FillMissing(Known);
    TestFalse(TEXT("Two saved actions on one key are still rejected"), Old.Valid());
    return true;
}
#endif
