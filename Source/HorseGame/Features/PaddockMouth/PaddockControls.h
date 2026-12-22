#pragma once

#include "CoreMinimal.h"
#include "InputCoreTypes.h"

namespace PaddockControls
{
enum class EAction : uint8
{
    LookLeft, LookRight, Call, Bite, Release, Kick, Flop,
    Tail, Brace, SelfRescue, ToyRescue, Reset, Veto, Guide, ActNatural, Count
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
    // An action newer than the rider's saved keys takes a free key when its default is in use, so a
    // game update never discards their bindings. Known marks the actions the file named.
    void FillMissing(const bool (&Known)[Count]);
};

const FMapping& Current();
EBindResult Set(EAction Action, FKey Key);
void Reset();
const FString& Display(EAction Action);
}
