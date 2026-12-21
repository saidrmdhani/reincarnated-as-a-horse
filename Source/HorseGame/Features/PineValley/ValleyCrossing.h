#pragma once

#include "CoreMinimal.h"

namespace PineValley
{
// The authored centre lines in Tools/PineValley/crossing.py, mirrored into Unreal centimetres.
inline const FVector2D FordTrail[] = {
    {-1000, 0}, {-1000, 400}, {-1100, 850}, {-900, 1200}, {-600, 1200},
    {0, 1200}, {500, 1100}, {800, 700}, {1000, 0},
};
inline const FVector2D HighTrail[] = {
    {-1100, 850}, {-1400, 1300}, {-1700, 2100}, {-1600, 2500}, {-1400, 2700}, {-1000, 2700},
    {-700, 2700}, {-100, 2700}, {500, 2700}, {900, 2400}, {1000, 1800}, {500, 1100},
};

inline bool OnCrossingTrail(const FVector2D& At, double Width)
{
    if (At.X < -2000 || At.X > 1300 || At.Y < -300 || At.Y > 3000)
        return false;
    for (TArrayView<const FVector2D> Trail : {MakeArrayView(FordTrail), MakeArrayView(HighTrail)})
        for (int32 Index = 1; Index < Trail.Num(); ++Index)
            if (FMath::PointDistToSegmentSquared(
                    FVector(At, 0), FVector(Trail[Index - 1], 0), FVector(Trail[Index], 0)) < FMath::Square(Width))
                return true;
    return false;
}
} // namespace PineValley
