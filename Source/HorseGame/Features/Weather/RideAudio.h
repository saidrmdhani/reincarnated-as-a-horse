#pragma once

#include <algorithm>

namespace Weather
{
// Listener-local exertion. A sustained run earns one recovery snort after slowing.
struct FRideAudio
{
    float Effort = 0;
    float BreathIn = 2;
    float BirdIn = 3;
    float Rush = 0;
    bool Winded = false;

    bool Step(float Speed, float Dt)
    {
        const float Pace = std::clamp((Speed - 140.f) / 630.f, 0.f, 1.f);
        const float Target = Pace * Pace;
        Rush += (Target - Rush) * std::min(1.f, Dt * 4.f);
        Effort += std::clamp(Pace - Effort, -Dt * .13f, Dt * .22f);
        Winded |= Effort > .75f;
        BreathIn -= Dt;
        BirdIn -= Dt;
        if (Winded && Speed < 190 && Effort < .65f)
        {
            Winded = false;
            BreathIn = 1.3f;
            return true;
        }
        return false;
    }

    bool CanSing(float Daylight, float Rain, float Snow) const
    {
        return BirdIn <= 0 && Daylight > .4f && Rain < .3f && Snow < .3f && Rush < .35f;
    }
};
}
