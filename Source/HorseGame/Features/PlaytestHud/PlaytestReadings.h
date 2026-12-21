#pragma once

#include "CoreMinimal.h"

// The Playtest HUD's readings and wording. No world needed, so the rules are unit tested.
namespace PlaytestHud
{
// Which debug overlays this player keeps on screen. Local to the machine; never replicated.
struct FOverlays
{
    bool bFps = false;
    bool bPing = false;
    bool Any() const { return bFps || bPing; }
    bool operator==(const FOverlays& Other) const { return bFps == Other.bFps && bPing == Other.bPing; }
};

// Counts engine frames over a short window. Each published reading is the average over that
// window, so a hitch shows up as a lower number instead of vanishing between two samples.
struct FFrameMeter
{
    double Window = .5;
    bool bValid = false;
    float Fps = 0;
    float FrameMs = 0;

    // Frame is the engine frame counter, Now a clock in seconds. Returns true on a new reading.
    bool Sample(uint64 Frame, double Now)
    {
        if (!bStarted || Frame < StartFrame || Now < StartTime)
        {
            bStarted = true;
            StartFrame = Frame;
            StartTime = Now;
            return false;
        }
        const double Span = Now - StartTime;
        if (Span < Window)
            return false;
        const uint64 Frames = Frame - StartFrame;
        bValid = Frames > 0;
        Fps = bValid ? float(double(Frames) / Span) : 0.f;
        FrameMs = bValid ? float(Span * 1000.0 / double(Frames)) : 0.f;
        StartFrame = Frame;
        StartTime = Now;
        return true;
    }

    void Reset()
    {
        bStarted = bValid = false;
        Fps = FrameMs = 0;
    }

  private:
    bool bStarted = false;
    uint64 StartFrame = 0;
    double StartTime = 0;
};

enum class ERole : uint8
{
    Offline, // standalone: no server at all
    Client,  // connected, or connecting, to a remote server
    Host,    // a listen server: this machine is the server
    Server   // a dedicated server has no local player
};

enum class ELink : uint8
{
    None,
    Connecting,
    Open,
    Closed
};

enum class EPing : uint8
{
    Offline, // no remote server: standalone
    Host,    // no remote server: this machine hosts
    Waiting, // connected but no round trip measured yet
    Live,
    Lost // the connection to the server closed; any old reading is stale
};

struct FPing
{
    EPing State = EPing::Offline;
    float Ms = 0;
};

// PlayerStateMs is the local player's own smoothed round trip, AvgLagSeconds the connection's
// latest average. Either can be zero before the first measurement.
inline FPing ReadPing(ERole Role, ELink Link, float PlayerStateMs, float AvgLagSeconds)
{
    switch (Role)
    {
    case ERole::Offline:
        return {EPing::Offline, 0};
    case ERole::Host:
    case ERole::Server:
        return {EPing::Host, 0};
    default:
        break;
    }
    if (Link == ELink::None || Link == ELink::Closed)
        return {EPing::Lost, 0};
    if (Link == ELink::Connecting)
        return {EPing::Waiting, 0};
    if (PlayerStateMs > 0)
        return {EPing::Live, PlayerStateMs};
    if (AvgLagSeconds > 0)
        return {EPing::Live, AvgLagSeconds * 1000.f};
    return {EPing::Waiting, 0};
}

inline bool PingAvailable(const FPing& Ping)
{
    return Ping.State == EPing::Live;
}

// "34 MS", "<1 MS" on a quiet loopback, or why there is no number.
inline FString PingValue(const FPing& Ping)
{
    switch (Ping.State)
    {
    case EPing::Live:
        return Ping.Ms < 1.f ? FString(TEXT("<1 MS")) : FString::Printf(TEXT("%d MS"), FMath::RoundToInt(Ping.Ms));
    case EPing::Host:
        return TEXT("HOST");
    case EPing::Waiting:
        return TEXT("...");
    case EPing::Lost:
        return TEXT("LOST");
    default:
        return TEXT("OFFLINE");
    }
}

inline FString FpsValue(const FFrameMeter& Meter)
{
    return Meter.bValid ? FString::Printf(TEXT("%d"), FMath::RoundToInt(Meter.Fps)) : FString(TEXT("..."));
}

inline FString FrameMsValue(const FFrameMeter& Meter)
{
    return Meter.bValid ? FString::Printf(TEXT("%.1f MS"), Meter.FrameMs) : FString(TEXT("..."));
}

// The 80 FPS gameplay floor from AGENTS.md. Below it the counter turns amber.
constexpr float FpsFloor = 80.f;

inline FString RoleValue(ERole Role)
{
    switch (Role)
    {
    case ERole::Client:
        return TEXT("CLIENT");
    case ERole::Host:
        return TEXT("HOST (LISTEN SERVER)");
    case ERole::Server:
        return TEXT("DEDICATED SERVER");
    default:
        return TEXT("OFFLINE");
    }
}

inline FString LinkValue(ERole Role, ELink Link)
{
    if (Role == ERole::Offline)
        return TEXT("NOT CONNECTED");
    if (Role != ERole::Client)
        return TEXT("HOSTING");
    switch (Link)
    {
    case ELink::Open:
        return TEXT("CONNECTED");
    case ELink::Connecting:
        return TEXT("CONNECTING");
    default:
        return TEXT("DISCONNECTED");
    }
}

// Metres with one decimal, from Unreal centimetres.
inline FString PositionValue(const FVector& Cm)
{
    return FString::Printf(TEXT("%.1f  %.1f  %.1f M"), Cm.X / 100.0, Cm.Y / 100.0, Cm.Z / 100.0);
}

// Ground speed from centimetres per second.
inline FString SpeedValue(double CmPerSecond)
{
    const double Ms = FMath::Max(0.0, CmPerSecond) / 100.0;
    return FString::Printf(TEXT("%.1f M/S  (%.0f KM/H)"), Ms, Ms * 3.6);
}

// "4:05" or "1:02:03".
inline FString ClockValue(double Seconds)
{
    const int64 S = FMath::Max<int64>(0, int64(Seconds));
    if (S >= 3600)
        return FString::Printf(TEXT("%lld:%02lld:%02lld"), S / 3600, (S / 60) % 60, S % 60);
    return FString::Printf(TEXT("%lld:%02lld"), S / 60, S % 60);
}

// Splits Words, joined by Separator, into lines no wider than Width as measured by Measure.
// A word wider than Width gets a line of its own.
inline TArray<FString> Wrap(const TArray<FString>& Words, const FString& Separator, float Width,
                            TFunctionRef<float(const FString&)> Measure)
{
    TArray<FString> Lines;
    FString Line;
    for (const FString& Word : Words)
    {
        const FString Candidate = Line.IsEmpty() ? Word : Line + Separator + Word;
        if (!Line.IsEmpty() && Measure(Candidate) > Width)
        {
            Lines.Add(Line + Separator.TrimEnd());
            Line = Word;
        }
        else
            Line = Candidate;
    }
    if (!Line.IsEmpty())
        Lines.Add(Line);
    return Lines;
}

// One label and value in a debug menu section. Unavailable values draw dimmed.
struct FRow
{
    FString Label;
    FString Value;
    bool bAvailable = true;
};

struct FSection
{
    FString Title;
    TArray<FRow> Rows;
};

// Everything the debug menu shows, rebuilt from the session on every refresh.
struct FSnapshot
{
    TArray<FSection> Sections;

    const FRow* Find(const FString& Section, const FString& Label) const
    {
        for (const FSection& S : Sections)
            if (S.Title == Section)
                for (const FRow& R : S.Rows)
                    if (R.Label == Label)
                        return &R;
        return nullptr;
    }
};

// The menu's section and row names, shared by the menu and its probes.
namespace Names
{
inline const TCHAR* Performance = TEXT("PERFORMANCE");
inline const TCHAR* Network = TEXT("NETWORK");
inline const TCHAR* Character = TEXT("CHARACTER");
inline const TCHAR* World = TEXT("WORLD AND SESSION");
} // namespace Names
} // namespace PlaytestHud
