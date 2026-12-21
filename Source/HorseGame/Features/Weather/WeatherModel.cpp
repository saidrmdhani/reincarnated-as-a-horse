#include "Features/Weather/WeatherModel.h"

namespace Weather
{
namespace
{
//                                 Cloud Rain  Snow  Wind  Fog   Mist  Storm Cold
constexpr float Table[][FAir::Num] = {
    /* Clear    */ {0.10f, 0.00f, 0.00f, 0.35f, 0.00f, 0.00f, 0.00f, 0.00f},
    /* Cloudy   */ {0.50f, 0.00f, 0.00f, 0.55f, 0.10f, 0.00f, 0.00f, 0.05f},
    /* Overcast */ {0.88f, 0.00f, 0.00f, 0.60f, 0.30f, 0.10f, 0.00f, 0.10f},
    /* Drizzle  */ {0.82f, 0.30f, 0.00f, 0.50f, 0.35f, 0.20f, 0.00f, 0.15f},
    /* Rain     */ {0.93f, 0.75f, 0.00f, 0.80f, 0.45f, 0.10f, 0.00f, 0.15f},
    /* Storm    */ {1.00f, 1.00f, 0.00f, 1.00f, 0.55f, 0.05f, 1.00f, 0.20f},
    /* Mist     */ {0.30f, 0.00f, 0.00f, 0.12f, 0.55f, 1.00f, 0.00f, 0.10f},
    /* After    */ {0.35f, 0.00f, 0.00f, 0.40f, 0.10f, 0.55f, 0.00f, 0.00f},
    /* Snow     */ {0.80f, 0.00f, 0.60f, 0.40f, 0.40f, 0.10f, 0.00f, 1.00f},
    /* Blizzard */ {1.00f, 0.00f, 1.00f, 1.00f, 0.75f, 0.00f, 0.00f, 1.00f},
};
const TCHAR* WeatherPresetNames[] = {TEXT("Clear"), TEXT("Cloudy"), TEXT("Overcast"), TEXT("Drizzle"), TEXT("Rain"),
                                     TEXT("Storm"), TEXT("Mist"), TEXT("After"), TEXT("Snow"), TEXT("Blizzard")};
static_assert(UE_ARRAY_COUNT(Table) == int32(EPreset::Count) && UE_ARRAY_COUNT(WeatherPresetNames) == int32(EPreset::Count));

// Window of the transition, as fractions of the blend, in which each channel moves.
// Arriving weather: cloud and wind lead, precipitation follows. Departing weather: the reverse.
//                                Cloud        Rain         Snow         Wind         Fog          Mist         Storm        Cold
constexpr float Rise[][2] = {{0, .55f}, {.45f, 1}, {.45f, 1}, {.1f, .6f}, {.2f, .8f}, {.3f, 1}, {.6f, 1}, {0, 1}};
constexpr float Fall[][2] = {{.35f, 1}, {0, .45f}, {0, .5f}, {.15f, .7f}, {.3f, 1}, {.2f, .8f}, {0, .4f}, {0, 1}};

float Smooth(float A, float B, float X)
{
    const float T = FMath::Clamp((X - A) / FMath::Max(B - A, 1e-4f), 0.f, 1.f);
    return T * T * (3 - 2 * T);
}

uint32 Hash(uint32 X)
{
    X ^= X >> 16;
    X *= 0x7feb352d;
    X ^= X >> 15;
    X *= 0x846ca68b;
    X ^= X >> 16;
    return X;
}
} // namespace

FAir Target(EPreset Preset)
{
    FAir Out;
    const int32 I = FMath::Clamp(int32(Preset), 0, int32(EPreset::Count) - 1);
    for (int32 C = 0; C < FAir::Num; ++C)
        Out[C] = Table[I][C];
    return Out;
}

const TCHAR* Name(EPreset Preset)
{
    return WeatherPresetNames[FMath::Clamp(int32(Preset), 0, int32(EPreset::Count) - 1)];
}

bool Parse(const FString& Text, EPreset& Out)
{
    for (int32 I = 0; I < int32(EPreset::Count); ++I)
        if (Text.Equals(WeatherPresetNames[I], ESearchCase::IgnoreCase))
        {
            Out = EPreset(I);
            return true;
        }
    return false;
}

FAir Air(const FCue& Cue, double Time)
{
    const FAir A = Target(Cue.From), B = Target(Cue.To);
    const float U = Cue.Blend <= 0 ? 1.f : float(FMath::Clamp((Time - Cue.Start) / Cue.Blend, 0.0, 1.0));
    FAir Out;
    for (int32 C = 0; C < FAir::Num; ++C)
    {
        const auto& W = B[C] >= A[C] ? Rise[C] : Fall[C];
        Out[C] = FMath::Lerp(A[C], B[C], Smooth(W[0], W[1], U));
    }
    return Out;
}

FGround Settled(EPreset Preset)
{
    const FAir A = Target(Preset);
    FGround G;
    G.Wet = A.Rain > 0 ? FMath::Min(1.f, 0.55f + A.Rain) : A.Mist * 0.35f;
    G.Puddle = A.Rain > 0.5f ? A.Rain : 0;
    G.Snow = A.Snow > 0 ? 1 : 0;
    G.Drip = A.Rain;
    if (Preset == EPreset::After)
        G.Wet = 0.75f, G.Puddle = 0.55f, G.Drip = 0.4f;
    return G;
}

void Step(FGround& G, const FAir& A, float Sun, float Dt)
{
    // Direct sun through the gaps in the cloud does most of the drying. Wind helps.
    const float Clear = FMath::Clamp(Sun * (1 - A.Cloud), 0.f, 1.f);
    const float Warm = 1 - A.Cold;
    const float Melt = G.Snow * Warm * (0.004f + 0.012f * Clear);
    const float Soak = A.Rain * 0.09f * (1 - G.Wet) + Melt * 3 * (1 - G.Wet);
    const float Dry = G.Wet * (0.0025f + 0.008f * Clear + 0.003f * A.Wind) * (1 - A.Rain) * (1 - A.Mist * .6f);
    G.Wet = FMath::Clamp(G.Wet + (Soak - Dry) * Dt, 0.f, 1.f);
    // Hollows only fill once the soil is saturated, and drain more slowly than the surface dries.
    const float Fill = FMath::Max(0.f, G.Wet - 0.55f) * A.Rain * 0.06f * (1 - G.Puddle) + Melt * (1 - G.Puddle);
    const float Drain = G.Puddle * (0.0018f + 0.006f * Clear) * (1 - A.Rain);
    G.Puddle = FMath::Clamp(G.Puddle + (Fill - Drain) * Dt, 0.f, 1.f);
    // Snow settles faster in a blizzard, and only stays while it is cold.
    G.Snow = FMath::Clamp(G.Snow + (A.Snow * 0.022f * (1 - G.Snow) - Melt) * Dt, 0.f, 1.f);
    // Eaves and boughs keep dripping for a while after the rain stops.
    G.Drip = FMath::Clamp(G.Drip + (A.Rain - G.Drip) * (A.Rain > G.Drip ? 0.25f : 0.02f) * Dt, 0.f, 1.f);
}

FGround Reconstruct(const FCue& Cue, double Time, float Sun)
{
    FGround G = Settled(Cue.From);
    // Twenty minutes settles every channel. Integrate the tail of anything older.
    constexpr double Step_ = 0.5, Horizon = 1200;
    const double Elapsed = Time - Cue.Start;
    if (Elapsed <= 0)
        return G;
    double T = Elapsed > Horizon ? Time - Horizon : Cue.Start;
    if (Elapsed > Horizon)
    {
        // Long after the turn the ground has followed the new preset; start from its own balance.
        G = Settled(Cue.To);
    }
    for (; T < Time; T += Step_)
        Step(G, Air(Cue, T), Sun, float(FMath::Min(Step_, Time - T)));
    return G;
}

FVector2D SunAngles(float Hour)
{
    // Sunrise near 06:30 and sunset near 19:00, highest at 12:45. Azimuth sweeps east to west.
    const float H = FMath::Fmod(FMath::Fmod(Hour, 24.f) + 24.f, 24.f);
    const float Elevation = 55.f * FMath::Sin(UE_PI * (H - 6.5f) / 12.5f) - (H < 6.5f || H > 19.f ? 8.f : 0.f);
    const float Azimuth = 90.f + (H - 6.f) * 15.f;
    return FVector2D(Elevation, Azimuth);
}

float Lightning(double Time, float StormStrength)
{
    if (StormStrength < 0.4f)
        return 0;
    // One chance in each 9-second slot, more often as the storm peaks. Two soft pulses per strike.
    constexpr double Slot = 9.0;
    const int64 Index = int64(FMath::FloorToDouble(Time / Slot));
    const uint32 H = Hash(uint32(Index * 2654435761u));
    if ((H & 0xffff) / 65535.f > (StormStrength - 0.4f) * 1.1f)
        return 0;
    const float Offset = 1.f + ((H >> 16) & 0xff) / 255.f * 6.f;
    const float Local = float(Time - Index * Slot) - Offset;
    if (Local < 0 || Local > 0.9f)
        return 0;
    const float Pulse = FMath::Exp(-Local * 9.f) + 0.6f * FMath::Exp(-FMath::Abs(Local - 0.32f) * 14.f);
    return FMath::Clamp(Pulse, 0.f, 1.f);
}
} // namespace Weather
