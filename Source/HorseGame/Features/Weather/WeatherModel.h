#pragma once

#include "CoreMinimal.h"

// Pure weather rules shared by the server, every client and the tests. Nothing here touches a world.
//
// The server replicates only intent: which preset the sky is moving from and to, when the change
// started and how long the sky takes to turn. Each client rebuilds everything else from that cue and
// server time, so a late joiner sees the same storm without any per-frame traffic.
namespace Weather
{
enum class EPreset : uint8
{
    Clear,
    Cloudy,
    Overcast,
    Drizzle,
    Rain,
    Storm,
    Mist,
    After, // Post-rain sunshine: broken cloud and rising mist.
    Snow,
    Blizzard,
    Count
};

// The fast "air" channels. Every value is 0..1.
struct FAir
{
    float Cloud = 0, Rain = 0, Snow = 0, Wind = 0, Fog = 0, Mist = 0, Storm = 0, Cold = 0;

    static constexpr int32 Num = 8;
    float& operator[](int32 I) { return (&Cloud)[I]; }
    float operator[](int32 I) const { return (&Cloud)[I]; }
};

// The slow ground channels, integrated over time. Every value is 0..1.
struct FGround
{
    float Wet = 0;    // Soil, timber and coats darken and gain a broken sheen.
    float Puddle = 0; // Water standing in hollows. Fills after the ground is soaked.
    float Snow = 0;   // Cover on exposed upward planes.
    float Drip = 0;   // Water still falling from eaves and boughs after the rain.
};

struct FCue
{
    EPreset From = EPreset::Clear;
    EPreset To = EPreset::Clear;
    double Start = 0; // Server seconds.
    float Blend = 0;  // Seconds for the sky to turn.
};

FAir Target(EPreset Preset);
const TCHAR* Name(EPreset Preset);
bool Parse(const FString& Text, EPreset& Out);

// The sky at Time. Channels move in a believable order: wind and cloud arrive before the first drop,
// and rain stops before the cloud breaks.
FAir Air(const FCue& Cue, double Time);

// The ground that would have settled after a long spell of this preset.
FGround Settled(EPreset Preset);

// One integration step. Wetness rises quickly in rain and dries slowly in sun; puddles follow the
// soaked ground; snow melts into wetness when it is warm.
void Step(FGround& Ground, const FAir& Air, float Sun, float Dt);

// Rebuild the ground at Time from the cue alone, deterministically on every peer.
FGround Reconstruct(const FCue& Cue, double Time, float Sun = 1);

// Sun elevation and azimuth in degrees for an hour of the day. Elevation is negative at night.
FVector2D SunAngles(float Hour);

// Brightness of a lightning flash at Time for a given storm strength, 0..1. Soft, rare and never a
// rapid strobe.
float Lightning(double Time, float Storm);
} // namespace Weather
