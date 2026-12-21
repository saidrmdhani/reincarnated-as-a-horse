#pragma once

#include "CoreMinimal.h"

namespace NaqeebAnimation
{
// An overlay is specified in component space. Remove the underlying local gait
// pose before applying it, so the pelvis and other translated bones do not carry
// the old stride into a pose that asks them to be still.
inline void ApplyBoneTurn(FTransform& Local, const FTransform& Rest, const FQuat& Parent,
                          const FQuat& Turn, const FVector& Shift, float Still)
{
    if (Still > 0)
    {
        Local.SetRotation(FQuat::Slerp(Local.GetRotation(), Rest.GetRotation(), Still));
        Local.SetTranslation(FMath::Lerp(Local.GetTranslation(), Rest.GetTranslation(), Still));
    }
    Local.SetRotation((Parent.Inverse() * Turn * Parent * Local.GetRotation()).GetNormalized());
    Local.AddToTranslation(Parent.UnrotateVector(Shift));
}
}
