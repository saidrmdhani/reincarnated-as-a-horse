#include "../../Source/HorseGame/Features/LearnedBehaviour/PopulationEvidence.h"
#include <cassert>
using namespace learnedbehaviour;
int main() {
    Ledger evidence;
    populationmotion::Ledger motion;
    assert(motion.addPopulation(42, 2, 3));
    assert(motion.addIndividual(42, 7, 4, 1.25, -3.5));
    Event learned{Kind::Learned, Action::BuildShelter, 10, 42, 7, 0, 4};
    Event built{Kind::Constructed, Action::BuildShelter, 11, 42, 7, 99, 4, 1.25, -3.5, 9};
    assert(recordObserved(evidence, motion, learned));
    auto wrong = built;
    wrong.x = 500;
    assert(!recordObserved(evidence, motion, wrong));
    assert(recordObserved(evidence, motion, built));
    assert(motion.recordDeath(1, 42, 7));
    auto dead = built;
    dead.object = 100;
    assert(!recordObserved(evidence, motion, dead));
    Event lost{Kind::Lost, Action::BuildShelter, 12, 42, 0, 99, 4};
    assert(recordObserved(evidence, motion, lost));
    assert(!evidence.object(99)->present);
}
