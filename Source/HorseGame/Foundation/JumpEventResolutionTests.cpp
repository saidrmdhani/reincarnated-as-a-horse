#include "Foundation/JumpEventResolution.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
using namespace JumpEventResolution;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJumpEventRetry, "HorseGame.Foundation.JumpEvent.RetryAndDedup",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FJumpEventRetry::RunTest(const FString&)
{
    FLedger Ledger(7);
    uint32 Id = 0;
    FResolution Ack;
    // The first move carrying an edge can be lost even when a later move is
    // acknowledged. A repeated EVENT, rather than that move ACK, carries it on.
    TestTrue(TEXT("Later carrier delivers original event"), Ledger.Submit({7, 1, EKind::Direct, 33000}, 100000) == ESubmit::Queued);
    TestTrue(TEXT("Grounded event gets exactly one attempt"), Ledger.Advance(100000, true, false, Id) == EAdvance::Attempt && Id == 1);
    TestTrue(TEXT("One attempt is in flight"), Ledger.Advance(100001, true, false, Id) == EAdvance::AwaitingFinish);
    TestTrue(TEXT("Successful actual takeoff resolves event"), Ledger.Finish(1, true));
    TestFalse(TEXT("Completion cannot alter terminal outcome"), Ledger.Finish(1, false));
    TestTrue(TEXT("Outcome is retained for explicit ack"), Ledger.PeekAck(Ack) && Ack.Id == 1 && Ack.Status == EStatus::Accepted);
    TestTrue(TEXT("Same ID received after early landing stays duplicate"), Ledger.Submit({7, 1, EKind::Direct, 40000}, 110000) == ESubmit::Duplicate);
    TestTrue(TEXT("Duplicate cannot trigger another takeoff"), Ledger.Advance(110000, true, false, Id) == EAdvance::Idle);
    TestTrue(TEXT("Consumer confirms the outcome"), Ledger.Ack(1));
    TestFalse(TEXT("Duplicate ack is harmless"), Ledger.Ack(1));
    TestTrue(TEXT("Old event cannot be reinserted after acknowledgement"), Ledger.Submit({7, 1, EKind::Direct, 50000}, 120000) == ESubmit::Retired);
    TestTrue(TEXT("A distinct next input remains valid"), Ledger.Submit({7, 2, EKind::Direct, 0}, 120000) == ESubmit::Queued);
    TestTrue(TEXT("Second input has its own attempt"), Ledger.Advance(120000, true, false, Id) == EAdvance::Attempt && Id == 2);
    TestTrue(TEXT("Engine rejection is recorded"), Ledger.Finish(2, false));
    TestTrue(TEXT("Rejected result is visible"), Ledger.PeekAck(Ack) && Ack.Id == 2 && Ack.Status == EStatus::Rejected);
    TestTrue(TEXT("Rejected input remains terminal"), Ledger.Submit({7, 2, EKind::Direct, 0}, 120000) == ESubmit::Duplicate && Ledger.Advance(120000, true, false, Id) == EAdvance::Idle);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJumpEventExpiry, "HorseGame.Foundation.JumpEvent.ExpiryAndEligibility",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FJumpEventExpiry::RunTest(const FString&)
{
    FLedger Ledger(1);
    uint32 Id = 0;
    FResolution Ack;
    TestTrue(TEXT("Buffered input enters ledger"), Ledger.Submit({1, 1, EKind::Buffered, 80000}, 200000) == ESubmit::Queued);
    TestTrue(TEXT("Airborne buffered request waits"), Ledger.Advance(200000, false, false, Id) == EAdvance::Waiting && Id == 1);
    TestTrue(TEXT("Retry cannot extend original deadline"), Ledger.Submit({1, 1, EKind::Buffered, 0}, 250000) == ESubmit::Duplicate);
    TestTrue(TEXT("Still inside original window"), Ledger.Advance(269999, false, false, Id) == EAdvance::Waiting);
    TestTrue(TEXT("Expiry at boundary wins over landing"), Ledger.Advance(270000, true, false, Id) == EAdvance::Expired);
    TestTrue(TEXT("Expiry is acknowledged explicitly"), Ledger.PeekAck(Ack) && Ack.Id == 1 && Ack.Status == EStatus::Expired && Ledger.Ack(1));
    TestTrue(TEXT("Fresh buffer enters ledger"), Ledger.Submit({1, 2, EKind::Buffered, 100000}, 300000) == ESubmit::Queued);
    TestTrue(TEXT("Landing inside window is eligible"), Ledger.Advance(349999, true, false, Id) == EAdvance::Attempt && Id == 2);
    TestTrue(TEXT("Successful buffered jump completes"), Ledger.Finish(2, true) && Ledger.Ack(2));
    TestTrue(TEXT("Direct input enters ledger"), Ledger.Submit({1, 3, EKind::Direct, 0}, 350000) == ESubmit::Queued);
    TestTrue(TEXT("Direct input is rejected without authority eligibility"), Ledger.Advance(350000, false, false, Id) == EAdvance::Rejected);
    TestTrue(TEXT("Rejected direct input cannot wait for a later landing"), Ledger.Advance(350001, true, false, Id) == EAdvance::Idle);
    TestTrue(TEXT("Rejected input can be acknowledged"), Ledger.Ack(3));
    TestTrue(TEXT("Next direct input enters ledger"), Ledger.Submit({1, 4, EKind::Direct, 0}, 350001) == ESubmit::Queued);
    TestTrue(TEXT("Authority coyote eligibility permits attempt"), Ledger.Advance(350001, false, true, Id) == EAdvance::Attempt && Id == 4);
    TestTrue(TEXT("Attempt has a terminal result"), Ledger.Finish(4, true));
    FLedger Ordered(3);
    TestTrue(TEXT("Buffered first event is queued"), Ordered.Submit({3, 1, EKind::Buffered, 149999}, 0) == ESubmit::Queued);
    TestTrue(TEXT("Later direct event is queued"), Ordered.Submit({3, 2, EKind::Direct, 0}, 0) == ESubmit::Queued);
    TestTrue(TEXT("Pending first event blocks later event"), Ordered.Advance(0, false, false, Id) == EAdvance::Waiting && Id == 1);
    TestTrue(TEXT("Expired first event resolves before second"), Ordered.Advance(1, true, false, Id) == EAdvance::Expired && Id == 1);
    TestTrue(TEXT("Second event can then attempt"), Ordered.Advance(1, true, false, Id) == EAdvance::Attempt && Id == 2);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJumpEventBounded, "HorseGame.Foundation.JumpEvent.OrderAndCapacity",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FJumpEventBounded::RunTest(const FString&)
{
    FLedger Ledger(2);
    uint32 Id = 0;
    FResolution Ack;
    TestTrue(TEXT("Future event waits for missing predecessor"), Ledger.Submit({2, 2, EKind::Direct, 0}, 0) == ESubmit::Gap);
    for (uint32 I = 1; I <= FLedger::Capacity; ++I)
        TestTrue(TEXT("Ordered event fits capacity"), Ledger.Submit({2, I, EKind::Direct, 0}, 0) == ESubmit::Queued);
    TestTrue(TEXT("Full ledger rejects new event without eviction"), Ledger.Submit({2, 9, EKind::Direct, 0}, 0) == ESubmit::Full && Ledger.Num() == FLedger::Capacity);
    TestFalse(TEXT("Cannot acknowledge pending event"), Ledger.Ack(1));
    TestTrue(TEXT("First event precedes second"), Ledger.Advance(0, true, false, Id) == EAdvance::Attempt && Id == 1);
    TestTrue(TEXT("First event succeeds"), Ledger.Finish(1, true));
    TestTrue(TEXT("Second event proceeds before first ack"), Ledger.Advance(1, true, false, Id) == EAdvance::Attempt && Id == 2);
    TestTrue(TEXT("Second event succeeds"), Ledger.Finish(2, true));
    TestFalse(TEXT("Out-of-order acknowledgement is refused"), Ledger.Ack(2));
    TestTrue(TEXT("First retained outcome remains first"), Ledger.PeekAck(Ack) && Ack.Id == 1 && Ledger.Ack(1));
    TestTrue(TEXT("Full event may be retried after capacity frees"), Ledger.Submit({2, 9, EKind::Direct, 0}, 1) == ESubmit::Queued);
    TestTrue(TEXT("Second outcome was not overwritten"), Ledger.PeekAck(Ack) && Ack.Id == 2 && Ledger.Ack(2));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJumpEventLifecycle, "HorseGame.Foundation.JumpEvent.EpochAndWrap",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FJumpEventLifecycle::RunTest(const FString&)
{
    FLedger Ledger(8, 150000, MAX_uint32);
    uint32 Id = 0;
    TestTrue(TEXT("Wrong session is refused"), Ledger.Submit({7, MAX_uint32, EKind::Direct, 0}, 10) == ESubmit::WrongEpoch);
    TestTrue(TEXT("Last sequence before wrap is accepted"), Ledger.Submit({8, MAX_uint32, EKind::Direct, 0}, 10) == ESubmit::Queued);
    TestTrue(TEXT("Reserved zero is invalid"), Ledger.Submit({8, 0, EKind::Direct, 0}, 10) == ESubmit::Invalid);
    TestTrue(TEXT("Sequence skips zero on wrap"), Ledger.Submit({8, 1, EKind::Direct, 0}, 10) == ESubmit::Queued);
    TestTrue(TEXT("First wrapped event executes first"), Ledger.Advance(10, true, false, Id) == EAdvance::Attempt && Id == MAX_uint32);
    TestTrue(TEXT("First event resolves and retires"), Ledger.Finish(MAX_uint32, true) && Ledger.Ack(MAX_uint32));
    TestTrue(TEXT("Old pre-wrap ID stays retired"), Ledger.Submit({8, MAX_uint32, EKind::Direct, 0}, 10) == ESubmit::Retired);
    TestTrue(TEXT("Next event executes after wrap"), Ledger.Advance(10, true, false, Id) == EAdvance::Attempt && Id == 1);
    TestTrue(TEXT("Clock regression is rejected"), Ledger.Advance(9, true, false, Id) == EAdvance::ClockError);
    FLedger NewSession(9);
    TestTrue(TEXT("Old epoch cannot leak into new session"), NewSession.Submit({8, 1, EKind::Direct, 0}, 0) == ESubmit::WrongEpoch);
    TestTrue(TEXT("New session starts with its own first ID"), NewSession.Submit({9, 1, EKind::Direct, 0}, 0) == ESubmit::Queued);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJumpEventRecovery, "HorseGame.Foundation.JumpEvent.GapsAndTransit",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FJumpEventRecovery::RunTest(const FString&)
{
    FLedger Ledger(11);
    uint32 Id = 0;
    FResolution Ack;
    TestTrue(TEXT("Second event cannot bypass missing first event"), Ledger.Submit({11, 2, EKind::Direct, 0}, 100000) == ESubmit::Gap);
    // The transport must retain the missing event even if it expires. Its
    // authority-observed age includes whatever delay the chosen clock accounts for.
    TestTrue(TEXT("Expired missing predecessor can still be delivered"), Ledger.Submit({11, 1, EKind::Direct, 160000}, 100000) == ESubmit::Queued);
    TestTrue(TEXT("Input aged beyond window in transit expires on receipt"), Ledger.Advance(100000, true, false, Id) == EAdvance::Expired && Id == 1);
    TestTrue(TEXT("Expired predecessor has an explicit outcome"), Ledger.PeekAck(Ack) && Ack.Id == 1 && Ack.Status == EStatus::Expired);
    TestTrue(TEXT("Later event can now be submitted"), Ledger.Submit({11, 2, EKind::Direct, 0}, 100000) == ESubmit::Queued);
    TestTrue(TEXT("Later input can progress without waiting for first ack"), Ledger.Advance(100000, true, false, Id) == EAdvance::Attempt && Id == 2);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJumpEventAttempt, "HorseGame.Foundation.JumpEvent.AttemptLifecycle",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FJumpEventAttempt::RunTest(const FString&)
{
    FLedger Ledger(12);
    uint32 Id = 0;
    FResolution Ack;
    TestTrue(TEXT("Two separate consumed requests are queued"),
             Ledger.Submit({12, 1, EKind::Direct, 0}, 0) == ESubmit::Queued &&
             Ledger.Submit({12, 2, EKind::Direct, 0}, 0) == ESubmit::Queued);
    TestTrue(TEXT("First request enters engine attempt"), Ledger.Advance(0, true, false, Id) == EAdvance::Attempt && Id == 1);
    TestTrue(TEXT("Unfinished attempt remains unresolved even after deadline"), Ledger.Advance(160000, true, false, Id) == EAdvance::AwaitingFinish && Id == 1);
    TestFalse(TEXT("Pending attempt cannot be acknowledged"), Ledger.PeekAck(Ack) || Ledger.Ack(1));
    TestTrue(TEXT("Caller resolves an abandoned attempt as failed only when it did not take effect"), Ledger.Finish(1, false));
    TestTrue(TEXT("Next event expires independently"), Ledger.Advance(160000, true, false, Id) == EAdvance::Expired && Id == 2);

    FLedger Resample(13);
    TestTrue(TEXT("Two requests are accepted into the ledger"),
             Resample.Submit({13, 1, EKind::Direct, 0}, 0) == ESubmit::Queued &&
             Resample.Submit({13, 2, EKind::Direct, 0}, 0) == ESubmit::Queued);
    TestTrue(TEXT("First request attempts while grounded"), Resample.Advance(0, true, false, Id) == EAdvance::Attempt && Id == 1);
    TestTrue(TEXT("First takeoff succeeds"), Resample.Finish(1, true));
    TestTrue(TEXT("Fresh falling state rejects next direct request"), Resample.Advance(0, false, false, Id) == EAdvance::Rejected && Id == 2);
    TestTrue(TEXT("A subsequent landing cannot replay rejected request"), Resample.Advance(1, true, false, Id) == EAdvance::Idle);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJumpEventAckPressure, "HorseGame.Foundation.JumpEvent.AcknowledgementPressure",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FJumpEventAckPressure::RunTest(const FString&)
{
    FLedger Ledger(14);
    uint32 Id = 0;
    FResolution Ack;
    for (uint32 I = 1; I <= FLedger::Capacity; ++I)
    {
        TestTrue(TEXT("Event is queued"), Ledger.Submit({14, I, EKind::Direct, 0}, 0) == ESubmit::Queued);
        TestTrue(TEXT("Synthetic failed attempt resolves"), Ledger.Advance(0, true, false, Id) == EAdvance::Attempt && Id == I && Ledger.Finish(I, false));
    }
    TestTrue(TEXT("Unacknowledged terminal outcomes fill bounded capacity"), Ledger.Num() == FLedger::Capacity && Ledger.Submit({14, 9, EKind::Direct, 0}, 0) == ESubmit::Full);
    TestTrue(TEXT("Lost outcome acknowledgement retains the first resolution"), Ledger.PeekAck(Ack) && Ack.Id == 1 && Ack.Status == EStatus::Rejected);
    TestTrue(TEXT("Retried terminal event remains duplicate while full"), Ledger.Submit({14, 1, EKind::Direct, 0}, 0) == ESubmit::Duplicate);
    TestTrue(TEXT("Explicit confirmation frees exactly one slot"), Ledger.Ack(1) && Ledger.Num() == FLedger::Capacity - 1);
    TestTrue(TEXT("Previously blocked event now fits"), Ledger.Submit({14, 9, EKind::Direct, 0}, 0) == ESubmit::Queued);
    TestTrue(TEXT("Next terminal is preserved in order"), Ledger.PeekAck(Ack) && Ack.Id == 2);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJumpEventWireWidth, "HorseGame.Foundation.JumpEvent.SequenceWidth",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FJumpEventWireWidth::RunTest(const FString&)
{
    FLedger Ledger(65536u, 150000, 65535u);
    uint32 Id = 0;
    TestTrue(TEXT("65535 is a valid sequence"), Ledger.Submit({65536u, 65535u, EKind::Direct, 0}, 0) == ESubmit::Queued);
    TestTrue(TEXT("65536 does not truncate to reserved zero"), Ledger.Submit({65536u, 65536u, EKind::Direct, 0}, 0) == ESubmit::Queued);
    TestTrue(TEXT("First sequence attempts"), Ledger.Advance(0, true, false, Id) == EAdvance::Attempt && Id == 65535u && Ledger.Finish(Id, false));
    TestTrue(TEXT("Second sequence remains distinct"), Ledger.Advance(0, true, false, Id) == EAdvance::Attempt && Id == 65536u);
    TestTrue(TEXT("Truncated epoch cannot impersonate original epoch"), Ledger.Submit({0, 65537u, EKind::Direct, 0}, 0) == ESubmit::WrongEpoch);
    return true;
}
#endif
