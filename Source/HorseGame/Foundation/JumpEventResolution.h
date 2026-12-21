#pragma once

#include "CoreMinimal.h"

// Prototype only: no movement, RPC, clock, acknowledgement transport or replay is
// connected here. The caller supplies a verified epoch and monotonically advancing
// authority simulation time in microseconds. It must validate ages and choose the
// window from server policy, not trust client-provided eligibility or deadlines.
// Submit only locally CONSUMED takeoff requests, never raw input presses. In
// particular, the existing single-slot jump buffer owns refresh/supersession
// before a consumed request is assigned an ID. This ledger does not replace it.
namespace JumpEventResolution
{
enum class EKind : uint8 { Direct, Buffered };
enum class EStatus : uint8 { Pending, Attempting, Accepted, Rejected, Expired };
enum class ESubmit : uint8 { Queued, Duplicate, Retired, Gap, Full, WrongEpoch, Invalid, ClockError };
enum class EAdvance : uint8 { Idle, Waiting, Attempt, AwaitingFinish, Rejected, Expired, ClockError };

struct FEvent
{
    uint32 Epoch = 0;
    uint32 Id = 0;
    EKind Kind = EKind::Direct;
    // Age of the ORIGINAL input at server observation, not age since retry or
    // merely at send time. Accounting for transit/queue delay and validating the
    // clock mapping are caller obligations; this helper cannot measure them.
    uint64 AgeMicros = 0;
};

struct FResolution
{
    uint32 Id = 0;
    EStatus Status = EStatus::Pending;
};

class FLedger
{
public:
    static constexpr int32 Capacity = 8;

    // IDs are consecutive within an epoch; zero is reserved. Epochs must be
    // issued by the authority when the owner/session changes. Sender and receiver
    // must not retain a packet across half the nonzero sequence space. Both
    // epoch and ID require 32-bit wire fields; truncating to 16 bits is invalid.
    // Strict ordering requires retrying every missing predecessor, including an
    // expired one, until it is submitted and terminally acknowledged.
    explicit FLedger(uint32 InEpoch, uint64 InWindowMicros = 150000, uint32 FirstId = 1)
        : Epoch(InEpoch), NextId(FirstId), WindowMicros(InWindowMicros) {}

    ESubmit Submit(const FEvent& Event, uint64 NowMicros)
    {
        if (!ObserveTime(NowMicros)) return ESubmit::ClockError;
        if (Event.Epoch != Epoch) return ESubmit::WrongEpoch;
        if (!Event.Id || !NextId || !WindowMicros ||
            (Event.Kind != EKind::Direct && Event.Kind != EKind::Buffered)) return ESubmit::Invalid;
        for (int32 I = 0; I < Count; ++I)
            if (Entries[I].Id == Event.Id) return ESubmit::Duplicate;
        if (Event.Id != NextId)
            return uint32(Event.Id - NextId) >= 0x80000000u ? ESubmit::Retired : ESubmit::Gap;
        if (Count == Capacity) return ESubmit::Full;
        const uint64 Remaining = Event.AgeMicros >= WindowMicros ? 0 : WindowMicros - Event.AgeMicros;
        if (Remaining > MAX_uint64 - NowMicros) return ESubmit::Invalid;
        Entries[Count++] = {Event.Id, Event.Kind, EStatus::Pending, NowMicros + Remaining};
        if (++NextId == 0) ++NextId;
        return ESubmit::Queued;
    }

    // Call repeatedly after terminal results to advance subsequent entries.
    // Completed entries stay available for acknowledgement and occupy capacity
    // until Ack is explicitly called in order. Only one attempt can be in flight.
    // The caller must resample authority ground/coyote state after each attempt;
    // reusing an earlier grounded snapshot could allow an extra jump.
    EAdvance Advance(uint64 NowMicros, bool bGrounded, bool bCoyoteEligible, uint32& OutId)
    {
        OutId = 0;
        if (!ObserveTime(NowMicros)) return EAdvance::ClockError;
        for (int32 I = 0; I < Count; ++I)
        {
            FEntry& Entry = Entries[I];
            if (IsTerminal(Entry.Status)) continue;
            OutId = Entry.Id;
            if (Entry.Status == EStatus::Attempting) return EAdvance::AwaitingFinish;
            if (NowMicros >= Entry.DeadlineMicros)
            {
                Entry.Status = EStatus::Expired;
                return EAdvance::Expired;
            }
            if (bGrounded || bCoyoteEligible)
            {
                Entry.Status = EStatus::Attempting;
                return EAdvance::Attempt;
            }
            if (Entry.Kind == EKind::Direct)
            {
                Entry.Status = EStatus::Rejected;
                return EAdvance::Rejected;
            }
            return EAdvance::Waiting;
        }
        return EAdvance::Idle;
    }

    // Called once after the engine actually tries the jump; failed attempts are
    // terminal rejections. A repeated completion cannot rewrite the result. The
    // caller must finish synchronously: Attempting does not expire because the
    // ledger cannot tell whether an abandoned external attempt changed physics.
    bool Finish(uint32 Id, bool bJumped)
    {
        for (int32 I = 0; I < Count; ++I)
            if (Entries[I].Id == Id && Entries[I].Status == EStatus::Attempting)
            {
                Entries[I].Status = bJumped ? EStatus::Accepted : EStatus::Rejected;
                return true;
            }
        return false;
    }

    bool PeekAck(FResolution& Out) const
    {
        if (!Count || !IsTerminal(Entries[0].Status)) return false;
        Out = {Entries[0].Id, Entries[0].Status};
        return true;
    }

    // Only call after the consumer has durably observed the resolution; the
    // transport protocol must define how that observation is confirmed. An RPC
    // being sent, or a later CMC move being acknowledged, is not confirmation.
    bool Ack(uint32 Id)
    {
        if (!Count || Entries[0].Id != Id || !IsTerminal(Entries[0].Status)) return false;
        for (int32 I = 1; I < Count; ++I) Entries[I - 1] = Entries[I];
        --Count;
        return true;
    }

    int32 Num() const { return Count; }

private:
    struct FEntry
    {
        uint32 Id = 0;
        EKind Kind = EKind::Direct;
        EStatus Status = EStatus::Pending;
        uint64 DeadlineMicros = 0;
    };
    static bool IsTerminal(EStatus Status)
    {
        return Status == EStatus::Accepted || Status == EStatus::Rejected || Status == EStatus::Expired;
    }
    bool ObserveTime(uint64 NowMicros)
    {
        if (bHasTime && NowMicros < LastTime) return false;
        LastTime = NowMicros;
        bHasTime = true;
        return true;
    }

    FEntry Entries[Capacity];
    int32 Count = 0;
    uint32 Epoch, NextId;
    uint64 WindowMicros, LastTime = 0;
    bool bHasTime = false;
};
}
