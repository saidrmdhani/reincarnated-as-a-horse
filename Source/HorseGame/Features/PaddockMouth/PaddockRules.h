#pragma once
#include "CoreMinimal.h"

namespace Paddock
{
// Capsule centre to target. Allow a short downward bite on hay at hoof level.
inline bool Reachable(const FVector& Delta, const FVector& Forward)
{
    const double Along = Delta.Dot(Forward);
    return Along >= 48 && Along <= 310 && FMath::Abs(Delta.Z) <= 145 &&
           Delta.SizeSquared2D() <= FMath::Square(325.) && Along >= 0.78 * Delta.Size2D();
}

inline FVector Mouth(const FVector& At, const FVector& Facing)
{
    return At + Facing * 175;
}
}
