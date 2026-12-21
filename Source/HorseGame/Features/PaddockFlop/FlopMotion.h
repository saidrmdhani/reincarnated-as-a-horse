#pragma once

#include "Features/PaddockFlop/PaddockFlop.h"

namespace PaddockFlopMotion
{
// Distances in cm. A slack tail cannot push the other horse forwards.
// Project gravity onto the surface. Friction arrests low-speed drift on level ground.
inline FVector Advance(FVector V, const FVector& Floor, FVector Pull, double Gravity, double Dt)
{
    if (!Floor.IsZero() && V.Z < 40)
    {
        V = FVector::VectorPlaneProject(V, Floor);
        V += FVector::VectorPlaneProject(FVector(0, 0, Gravity), Floor) * Dt;
        const double Speed = V.Size();
        V = V.GetSafeNormal() * FMath::Max(0., Speed - (58. + Speed * .46) * Dt);
    }
    else
        V.Z += Gravity * Dt;
    const double Stretch = Pull.Size2D() - 36.;
    if (Stretch > 0.)
    {
        const FVector Axis = Pull.GetSafeNormal2D();
        const double Force = 27. * Stretch - 7. * FVector::DotProduct(V, Axis);
        V += Axis * (FMath::Clamp(Force, 0., 2450.) * Dt);
    }
    return V.GetClampedToMaxSize(1360.);
}

inline bool CanTow(EPaddockPosture State, bool bRiderDown, double Distance, double SecondsLeft)
{
    return State == EPaddockPosture::Tail && !bRiderDown && Distance <= 490 && SecondsLeft <= 0;
}
}
