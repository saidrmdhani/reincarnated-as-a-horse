#include "../../Source/HorseGame/Features/LearnedBehaviour/LearnedBehaviour.h"
#include <cassert>
#include <limits>
using namespace learnedbehaviour;

int main() {
    Ledger empty;
    assert(empty.objects().empty()); // Aggregate knowledge alone creates nothing.
    Event learned{Kind::Learned, Action::BuildShelter, 10, 42, 7};
    Event built{Kind::Constructed, Action::BuildShelter, 11, 42, 7, 99, 4, 1.25, -3.5, 9};
    Event lost{Kind::Lost, Action::BuildShelter, 12, 42, 0, 99, 4};
    assert(!empty.record(built)); // Action must have been learned by this individual.
    assert(empty.history().empty());
    assert(empty.record(learned));
    auto wrong = built;
    wrong.individual = 8;
    assert(!empty.record(wrong));
    wrong = built;
    wrong.population = 43;
    assert(!empty.record(wrong));
    assert(empty.record(built));
    assert(empty.object(99) && empty.object(99)->present);
    assert(!empty.record(built));
    Ledger loaded;
    assert(loaded.load(empty.save()));
    assert(loaded.object(99)->present && loaded.object(99)->x == 1.25);
    assert(loaded.record(lost));
    assert(!loaded.object(99)->present && loaded.object(99)->lostAt == 12);
    assert(!loaded.record(lost));
    Ledger afterLoss;
    assert(afterLoss.load(loaded.save()));
    assert(afterLoss.history().size() == 3 && !afterLoss.object(99)->present);
    built.tick = 13;
    assert(!afterLoss.record(built)); // Lost IDs cannot silently respawn.
    const auto snapshot = afterLoss.save();
    assert(!afterLoss.load(snapshot + "junk"));
    assert(!afterLoss.load("LEARNED_BEHAVIOUR 1 1\n2 1 1 42 7 99 4 0 0 0\n"));
    assert(afterLoss.save() == snapshot);
    Event bad = learned;
    bad.tick = 13;
    bad.individual = 9;
    bad.x = std::numeric_limits<double>::infinity();
    assert(!afterLoss.record(bad));
    assert(afterLoss.save() == snapshot);
}
