#pragma once

#include "Foundation/PastureProbe.h"
#include "PlaytestHudProbe.generated.h"

class APlayerState;

// Two clients with different frame caps. Each compares its FPS reading with its own frame timing,
// then the lower player id raises its cap: only that client's reading may move.
// ./Tools/test-server.sh PlaytestFpsProbe
UCLASS()
class UPlaytestFpsProbe : public UPastureProbe
{
    GENERATED_BODY()
  protected:
    void Drive(AHorseRunner& Self, float DeltaTime) override;

  private:
    struct FWindow
    {
        int32 Frames = 0;
        double Seconds = 0;
        float Fps() const { return Seconds > 0 ? float(Frames / Seconds) : 0.f; }
    };
    int32 Phase = 0;
    bool bChanger = false;
    float Before = 0;
    FWindow First, Second;
};

UCLASS()
class UPlaytestFpsProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
  public:
    UPlaytestFpsProbeFeature() { ProbeClass = UPlaytestFpsProbe::StaticClass(); }
};

// Two clients; the lower player id adds 200 ms of outgoing delay, holds it, then removes it. Its
// ping must rise and recover. The other client's own ping must stay low while the server's view of
// the delayed peer rises, so the delay was real and only one reading moved.
// ./Tools/test-server.sh PlaytestPingProbe
UCLASS()
class UPlaytestPingProbe : public UPastureProbe
{
    GENERATED_BODY()
  protected:
    void Drive(AHorseRunner& Self, float DeltaTime) override;

  private:
    void SetLag(int32 Ms);
    int32 Phase = 0;
    bool bDelayed = false;
    float Baseline = -1;
    float LagAt = 0;
    float OwnPeak = 0;
    float PeerPeak = 0;
};

UCLASS()
class UPlaytestPingProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
  public:
    UPlaytestPingProbeFeature() { ProbeClass = UPlaytestPingProbe::StaticClass(); }
};

// The debug menu's readings on two clients. The lower player id gallops and jumps while the other
// stands still, so a menu that read the wrong horse fails on one of them. Also checks the network
// and session rows against this test's known session.
// ./Tools/test-server.sh PlaytestMenuProbe
UCLASS()
class UPlaytestMenuProbe : public UPastureProbe
{
    GENERATED_BODY()
  protected:
    void Drive(AHorseRunner& Self, float DeltaTime) override;

  private:
    int32 Phase = 0;
    bool bRider = false;
    bool bSawGallop = false;
    bool bSawAirborne = false;
    bool bSawStill = false;
};

UCLASS()
class UPlaytestMenuProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
  public:
    UPlaytestMenuProbeFeature() { ProbeClass = UPlaytestMenuProbe::StaticClass(); }
};

// Not a probe: turns both overlays on (without saving) and opens the debug menu on a rendered
// client, for the 80 FPS check with everything visible and for screenshots.
// FEATURES=RailFixture,RailJumpProbe,PlaytestHudReview ./Tools/perf-check.sh
// Add -PlaytestHudShots for the review captures; see Tools/PlaytestHud/review.sh.
UCLASS()
class UPlaytestHudReviewFeature : public UPastureFeature
{
    GENERATED_BODY()
  public:
    void OnWorldBeginPlay(UWorld& World) override;

  private:
    void Step();
    FTimerHandle Timer;
    int32 Steps = 0;
    int32 Held = 0;
    bool bShots = false;
};
