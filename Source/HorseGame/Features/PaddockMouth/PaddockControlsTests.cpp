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
    TestEqual(TEXT("An unused key can replace release"), Keys.TrySet(EAction::Release, EKeys::Z), EBindResult::Saved);
    TestEqual(TEXT("The old key can then be reused"), Keys.TrySet(EAction::Bite, EKeys::X), EBindResult::Saved);
    TestTrue(TEXT("Swapped controls remain valid"), Keys.Valid());
    Keys.Keys[int32(EAction::Guide)] = EKeys::Z;
    TestFalse(TEXT("A damaged file with duplicate keys is rejected"), Keys.Valid());
    return true;
}
#endif
