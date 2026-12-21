#pragma once

namespace PassengerRules
{
// A three-horse tower: one mobile carrier and at most two passengers.
constexpr int MaxHorses = 3;
constexpr double JoinDistance = 320.;

inline bool CanJoin(bool offered, bool occupied, bool sameHorse, bool alreadyMounted,
                    bool down, int carrierDepth, int passengerHeight, double distance)
{
    return offered && !occupied && !sameHorse && !alreadyMounted && !down &&
        carrierDepth > 0 && passengerHeight > 0 &&
        carrierDepth + passengerHeight <= MaxHorses && distance >= 0. && distance <= JoinDistance;
}
}
