#include "Features/PaddockMouth/PaddockControls.h"

namespace PaddockControls
{
namespace
{
constexpr const TCHAR* Section = TEXT("PaddockKeys");
const TCHAR* Labels[] = {TEXT("LOOK LEFT"), TEXT("LOOK RIGHT"), TEXT("CALL"), TEXT("BITE / DROP"), TEXT("RELEASE"),
    TEXT("KICK"), TEXT("FLOP / STAND"), TEXT("OFFER TAIL"), TEXT("BRACE"), TEXT("SELF RESCUE"),
    TEXT("RECOVER TOY"), TEXT("RESET / AGREE"), TEXT("VETO"), TEXT("SHOW GUIDE"),
    TEXT("ACT NATURAL")};
const TCHAR* Names[] = {TEXT("LookLeft"), TEXT("LookRight"), TEXT("Call"), TEXT("Bite"), TEXT("Release"), TEXT("Kick"),
    TEXT("Flop"), TEXT("Tail"), TEXT("Brace"), TEXT("SelfRescue"), TEXT("ToyRescue"), TEXT("Reset"), TEXT("Veto"), TEXT("Guide"), TEXT("ActNatural")};
static_assert(UE_ARRAY_COUNT(Labels) == Count && UE_ARRAY_COUNT(Names) == Count);

struct FStore
{
    FMapping Mapping;
    FString Displays[Count];
    FStore()
    {
        FMapping Loaded;
        bool Known[Count] = {};
        for (int32 I = 0; I < Count; ++I)
        {
            FString Value;
            if (GConfig->GetString(Section, Names[I], Value, GGameUserSettingsIni))
            {
                Loaded.Keys[I] = FKey(FName(*Value));
                Known[I] = true;
            }
        }
        Loaded.FillMissing(Known);
        // A damaged or hand-edited file cannot silently remove release or make
        // two independent actions fire on one press.
        if (Loaded.Valid())
            Mapping = Loaded;
        Refresh();
    }
    void Refresh()
    {
        for (int32 I = 0; I < Count; ++I)
            Displays[I] = Mapping.Keys[I].GetDisplayName().ToString().ToUpper();
    }
    void Save() const
    {
        for (int32 I = 0; I < Count; ++I)
            GConfig->SetString(Section, Names[I], *Mapping.Keys[I].GetFName().ToString(), GGameUserSettingsIni);
        GConfig->Flush(false, GGameUserSettingsIni);
    }
};

FStore& Store()
{
    static FStore Value;
    return Value;
}
}

const TCHAR* Label(EAction Action) { return Labels[int32(Action)]; }
const TCHAR* ConfigName(EAction Action) { return Names[int32(Action)]; }

namespace
{
// Shared movement, menus, wardrobe, global/debug actions and modifier
// keys remain available. The Paddock's existing defaults are permitted.
TConstArrayView<FKey> AllowedKeys()
{
    static const FKey Keys[] = {
        EKeys::E, EKeys::F, EKeys::G, EKeys::M, EKeys::N, EKeys::O, EKeys::Q, EKeys::R,
        EKeys::T, EKeys::U, EKeys::V, EKeys::X, EKeys::Y, EKeys::Z,
        EKeys::Zero, EKeys::Five, EKeys::Six, EKeys::Seven, EKeys::Eight, EKeys::Nine,
        EKeys::F1, EKeys::F2, EKeys::F3, EKeys::F4, EKeys::F7, EKeys::F8, EKeys::F9, EKeys::F10, EKeys::F12,
        EKeys::Home, EKeys::End, EKeys::Insert, EKeys::Delete, EKeys::PageUp, EKeys::PageDown,
        EKeys::Up, EKeys::Down, EKeys::Left, EKeys::Right
    };
    return Keys;
}
}

bool Allowed(FKey Key)
{
    for (const FKey& Candidate : AllowedKeys())
        if (Key == Candidate)
            return true;
    return false;
}

FMapping::FMapping()
    : Keys{EKeys::Q, EKeys::E, EKeys::N, EKeys::G, EKeys::X, EKeys::V, EKeys::F,
           EKeys::T, EKeys::Y, EKeys::R, EKeys::U, EKeys::Home, EKeys::End, EKeys::F1, EKeys::Z}
{
}

EBindResult FMapping::TrySet(EAction Action, FKey Key)
{
    const int32 Index = int32(Action);
    if (Index < 0 || Index >= Count || !Allowed(Key) || (Key == EKeys::N && Action != EAction::Call))
        return EBindResult::Reserved;
    for (int32 I = 0; I < Count; ++I)
        if (I != Index && Keys[I] == Key)
            return EBindResult::InUse;
    Keys[Index] = Key;
    return EBindResult::Saved;
}

bool FMapping::Valid() const
{
    for (int32 I = 0; I < Count; ++I)
    {
        if (!Allowed(Keys[I]) || (Keys[I] == EKeys::N && EAction(I) != EAction::Call))
            return false;
        for (int32 J = 0; J < I; ++J)
            if (Keys[I] == Keys[J])
                return false;
    }
    return true;
}

void FMapping::FillMissing(const bool (&Known)[Count])
{
    const auto Taken = [this](int32 Except, FKey Key) {
        for (int32 I = 0; I < Count; ++I)
            if (I != Except && Keys[I] == Key)
                return true;
        return false;
    };
    for (int32 I = 0; I < Count; ++I)
    {
        if (Known[I] || !Taken(I, Keys[I]))
            continue;
        for (const FKey& Candidate : AllowedKeys())
            // M asks a wild herd to graze (Succession). A rider may choose it, but never gets it unasked.
            if (Candidate != EKeys::N && Candidate != EKeys::M && !Taken(I, Candidate))
            {
                Keys[I] = Candidate;
                break;
            }
    }
}

const FMapping& Current() { return Store().Mapping; }

EBindResult Set(EAction Action, FKey Key)
{
    auto& State = Store();
    const EBindResult Result = State.Mapping.TrySet(Action, Key);
    if (Result == EBindResult::Saved)
    {
        State.Refresh();
        State.Save();
    }
    return Result;
}

void Reset()
{
    auto& State = Store();
    State.Mapping = FMapping();
    State.Refresh();
    State.Save();
}

const FString& Display(EAction Action)
{
    return Store().Displays[int32(Action)];
}
}
