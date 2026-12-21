#pragma once

#include "CoreMinimal.h"
#include "InputCoreTypes.h"

namespace PaddockControls
{
enum class EAction : uint8
{
    LookLeft, LookRight, Call, Bite, Release, Kick, Flop,
    Tail, Brace, SelfRescue, ToyRescue, Reset, Veto, Guide, Count
};
constexpr int32 Count = int32(EAction::Count);

enum class EBindResult : uint8 { Saved, Reserved, InUse };

const TCHAR* Label(EAction Action);
const TCHAR* ConfigName(EAction Action);
bool Allowed(FKey Key);

struct FMapping
{
    FKey Keys[Count];
    FMapping();
    FKey Get(EAction Action) const { return Keys[int32(Action)]; }
    EBindResult TrySet(EAction Action, FKey Key);
    bool Valid() const;
};

const FMapping& Current();
EBindResult Set(EAction Action, FKey Key);
void Reset();
const FString& Display(EAction Action);
}
