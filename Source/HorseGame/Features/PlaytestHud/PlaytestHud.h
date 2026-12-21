#pragma once

#include "Features/PlaytestHud/PlaytestReadings.h"
#include "Engine/TimerHandle.h"
#include "Foundation/PastureFeature.h"
#include "PlaytestHud.generated.h"

class APlayerController;

namespace PlaytestHud
{
// The generators whose replicated Seed the menu shows, by class path, read through reflection so
// this slice never edits theirs. HorseGame.PlaytestHud.SeedSources fails if one is renamed.
struct FSeedSource
{
    const TCHAR* Class;
    const TCHAR* Label;
};
TConstArrayView<FSeedSource> SeedSources();
// A number property by name, such as a Health meter or a generator's private Seed.
bool PlaytestReadNumber(const UObject* Object, FName Name, double& Out);
} // namespace PlaytestHud
class SPlaytestMenu;
class SPlaytestOverlay;

// The playtest debug tools on every client: an FPS counter and a ping reading that each player can
// keep on screen, and a debug menu (F6) that inspects performance, networking, the local
// character and the session. Everything here is local and read-only. It sends no RPCs and changes
// no replicated state, so a client cannot use it to alter its stats or the shared world.
UCLASS()
class UPlaytestHudFeature : public UPastureFeature
{
    GENERATED_BODY()
  public:
    UPlaytestHudFeature();
    void OnWorldBeginPlay(UWorld& World) override;
    void Deinitialize() override;

    // The overlays this player keeps on screen, kept across travel. bRemember also saves them to
    // this machine's GameUserSettings.ini; scripted runs pass false so they never touch it.
    const PlaytestHud::FOverlays& Overlays() const;
    void SetOverlays(const PlaytestHud::FOverlays& Choice, bool bRemember = true);

    // Readings refresh four times a second while an overlay or the menu shows, or while Watch is set.
    const PlaytestHud::FFrameMeter& Frames() const { return Meter; }
    PlaytestHud::FPing Ping() const { return LastPing; }
    // The debug menu's contents for the current session, built now.
    PlaytestHud::FSnapshot BuildSnapshot() const;
    const PlaytestHud::FSnapshot& Snapshot() const { return Shown; }
    // Keeps readings fresh without anything on screen, for probes on headless clients.
    void Watch(bool bOn);
    // True while the 4 Hz refresh runs. With nothing showing and no Watch, it must be false.
    bool IsRefreshing() const;

    bool IsMenuOpen() const { return Menu.IsValid(); }
    void ToggleMenu();
    void CloseMenu();

    PlaytestHud::ERole Role() const;
    PlaytestHud::ELink Link() const;
    // The Trail Menu or the Rebirth Office has the screen and the keyboard.
    bool OtherMenuOpen() const;

  private:
    void Attach();
    void Refresh();
    void UpdateTimer();
    void UpdateOverlay();

    PlaytestHud::FFrameMeter Meter;
    PlaytestHud::FPing LastPing;
    PlaytestHud::FSnapshot Shown;
    TSharedPtr<SPlaytestOverlay> Overlay;
    TSharedPtr<SPlaytestMenu> Menu;
    TWeakObjectPtr<APlayerController> Player;
    FTimerHandle AttachTimer;
    FTimerHandle RefreshTimer;
    bool bWatch = false;
};
