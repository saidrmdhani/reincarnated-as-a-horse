#pragma once

// Plain rules for the two display-only meters. No Unreal types, so the HUD and tests share them.
namespace horsemeters
{
enum class Meter : unsigned char
{
    Health,
    Happiness
};

constexpr int kMin = 0;
constexpr int kMax = 100;

// Every horse starts healthy and content, with room to be delighted later.
constexpr int kStartHealth = 100;
constexpr int kStartHappiness = 75;

// A value the server has not sent yet. The HUD hides the meters until both arrive.
constexpr int kUnknown = -1;

constexpr int clampLevel(int Value)
{
    return Value < kMin ? kMin : Value > kMax ? kMax : Value;
}

constexpr int startLevel(Meter Which)
{
    return Which == Meter::Health ? kStartHealth : kStartHappiness;
}

constexpr const char* label(Meter Which)
{
    return Which == Meter::Health ? "HEALTH" : "HAPPINESS";
}

// How much of a bar to fill, from 0 to 1. Unknown values fill nothing.
constexpr float fill(int Value)
{
    return Value <= kMin ? 0.f : float(clampLevel(Value)) / float(kMax);
}
} // namespace horsemeters
