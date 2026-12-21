#pragma once
#include "Features/TrailMenu/TrailRules.h"
#include "Features/TrailMenu/TrailField.h"
#include "Foundation/PastureFeature.h"
#include "TrailMenu.generated.h"

class STrailMenu;
class STrailHud;
class UNetDriver;

namespace TrailMenu
{
enum class EPage
{
    Title,
    Session,
    Open,
    Join,
    Riding,
    Failed,
    Herd,
    Invite,
    Leave,
    SendHome,
    Settings,
    Controls,
    PaddockKeys
};

// Why the rider last came back to the title. Kept across travel; the title shows it once.
FExit& LastExit();

// A short notice on the riding HUD.
struct FNotice
{
    FString Text;
    double Shown = 0;
};
} // namespace TrailMenu

// The title, the Escape menu and the shared-field pages, plus the quiet riding HUD.
UCLASS()
class UTrailMenuFeature : public UPastureFeature
{
    GENERATED_BODY()
  public:
    UTrailMenuFeature();
    void OnWorldBeginPlay(UWorld& World) override;
    void Deinitialize() override;
    void Ride();

    // Rebirth Office hooks. Each works only while the HorseStyles feature is enabled.
    bool CanReincarnate() const;
    // Runs Then at once for a player with a saved look. Otherwise opens the office first and runs
    // Then only if they stamp a look. Backing out returns to the menu.
    void FirstLook(TFunction<void()> Then);
    // Opens the office from the menu. Afterwards, returns to the menu or resumes riding.
    void Reincarnate(bool bBackToMenu);

    // Shared fields.
    bool InField() const;
    bool IsHost() const;
    FString FieldName() const;
    // The host's code when online play gives one, otherwise how to reach this field by address.
    FString InviteText(bool& bIsCode) const;
    // Opens the current place as a field through online play, or as an IP listen server.
    void OpenField(int32 Place, int32 Horses, const FString& Name);
    // Rides to a code or an address. Returns false, with Failure set, when it cannot even start.
    bool JoinField(const FString& Target, bool bCode, TrailMenu::EFailure& Failure);
    void CancelJoin();
    // 0 knocking, 1 checking paperwork, 2 walking in.
    int32 JoinStep() const;
    // A guest leaves; a host closes the field for everyone.
    void LeaveField();
    void SendHome(APlayerState* Rider);
    // Default name for a new field.
    FString SuggestedFieldName() const;

    // Extra Escape-menu entries from other slices, listed above SETTINGS while riding. Choosing one
    // closes the menu, then runs it. Adding a label twice replaces its action.
    void AddSessionEntry(const FString& Label, TFunction<void()> Run);
    void RemoveSessionEntry(const FString& Label);

    const TArray<TrailMenu::FNotice>& Notices() const { return Hud; }
    double ChipUntil() const { return Chip; }
    bool IsMenuOpen() const;

  private:
    friend class STrailMenu;
    void Attach();
    void Watch();
    void OnNetworkFailure(UWorld* World, UNetDriver* Driver, ENetworkFailure::Type Type, const FString& Error);
    void Fail(TrailMenu::EFailure Failure, const FString& Status = FString());
    void RunJoinProbe();
    void RunReview();
    void Open() { OpenAt(TrailMenu::EPage::Session); }
    void OpenAt(TrailMenu::EPage Page);
    void OpenHerd();
    void OpenInvite();
    bool Restyle(TFunction<void(bool bStamped)> Done);
    void ShowMenu();
    void Notice(const FString& Text);
    void TravelToTitle();
    TSharedPtr<STrailMenu> Menu;
    TSharedPtr<STrailHud> HudWidget;
    TWeakObjectPtr<APlayerController> Player;
    TWeakObjectPtr<AActor> TitleCamera;
    TrailMenu::FHerdWatch Herd;
    TArray<TrailMenu::FNotice> Hud;
    FString LanAddress;
    FString HostName;
    double Chip = 0;
    double JoinStarted = 0;
    FTimerHandle Retry;
    FTimerHandle WatchTimer;
    TArray<TPair<FString, TFunction<void()>>> SessionEntries;
};
