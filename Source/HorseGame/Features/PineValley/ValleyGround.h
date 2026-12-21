#pragma once

#include "Features/PineValley/ValleyCrossing.h"
#include "Features/PineValley/ValleyLayout.h"

// The shape of the valley floor, mirrored from Tools/PineValley/ground.py so grass and flowers planted at
// runtime sit on the modelled ground. Inputs and results are Unreal centimetres. Change both together.
namespace PineValley
{
struct FPad
{
    FVector2D At;
    double Radius;
};
inline FPad LevelUnder(const pinevalley::Building& B, double Radius)
{
    return {{B.x, B.y}, Radius};
}
// Cabins, the mill and the date clearing stay level.
inline const FPad Pads[] = {LevelUnder(pinevalley::kBuildings[0], 600), LevelUnder(pinevalley::kBuildings[1], 600),
    LevelUnder(pinevalley::kBuildings[2], 600), LevelUnder(pinevalley::kBuildings[3], 450), {{5650, -480}, 600}};

inline double Smooth(double A, double B, double X)
{
    return FMath::SmoothStep(A, B, X);
}

// Distance to either worn crossing route.
inline double RouteDistance(const FVector2D& At)
{
    double Best = MAX_dbl;
    for (TArrayView<const FVector2D> Trail : {MakeArrayView(FordTrail), MakeArrayView(HighTrail)})
        for (int32 Index = 1; Index < Trail.Num(); ++Index)
            Best = FMath::Min(Best, FVector2D::Distance(At, FMath::ClosestPointOnSegment2D(At, Trail[Index - 1], Trail[Index])));
    return Best;
}

// How far the waterline wanders outside the straight channel.
inline double BankOut(const FVector2D& At)
{
    const double Y = -At.Y / 100, Side = At.X < -400 ? -1 : 1;
    const double Calm = Smooth(3.4, 7, FMath::Abs(Y)) * Smooth(3, 6, FMath::Abs(Y + 27));
    const double Wave = 0.5 + 0.3 * FMath::Sin(0.41 * Y + 1.7 * Side) + 0.2 * FMath::Sin(0.93 * Y - 0.8 * Side);
    return 100 * (0.05 + Calm * (0.2 + 1.15 * Wave));
}

// Dry ground. The stream is cut below this.
inline double GroundHeight(const FVector2D& At)
{
    const double X = At.X / 100, Y = -At.Y / 100;
    const double Path = -pinevalley::trailY(float(At.X)) / 100;
    const double Away = FMath::Min(FMath::Abs(Y - Path), RouteDistance(At) / 100);
    double Level = Smooth(4.8, 15, Away) * Smooth(5.2, 15, FMath::Abs(X + 4));
    for (const FPad& Pad : Pads)
        Level *= Smooth(Pad.Radius, Pad.Radius + 800, FVector2D::Distance(At, Pad.At));
    if (Level <= 0)
        return 0;
    const double Roll = 1.25 + 0.55 * FMath::Sin(0.11 * X + 1.3) * FMath::Cos(0.09 * Y - 0.4) +
        0.38 * FMath::Sin(0.21 * X - 0.16 * Y + 2.1) + 0.24 * FMath::Sin(0.33 * Y + 0.12 * X);
    const double Rim = FMath::Min(FMath::Min(X + 71, 63 - X), FMath::Min(Y + 65, 65 - Y));
    return 100 * Level * (Roll + 3.4 * (1 - Smooth(0, 24, Rim)));
}
} // namespace PineValley
