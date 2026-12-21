#include "PopulationMotion.h"
#include <cassert>
#include <limits>
using namespace populationmotion;
int main() {
    planet::Cell cell;
    cell.herd = .02; cell.hunters = .3; cell.grazers.culture.origin = 42;
    const auto observation = observe(cell);
    assert(observation.grazerDensity == .02 && observation.predatorDensity == .3 && observation.origin == 42);
    Ledger l;
    assert(l.populations.empty()); // Aggregate density did not create animals.
    assert(l.addPopulation(1, 42, 3));
    assert(l.addIndividual(1, 101, 4, 0, 0));
    assert(l.addIndividual(1, 102, 4, 1, 0));
    assert(l.addPopulation(2, 42, 3));
    assert(!l.addIndividual(2, 101, 4, 0, 0));
    assert(l.setExpanded(1, true));
    Move m{10, 1, 101, 4, 5, .2, .3};
    assert(l.cross(m, false) == Result::Rejected);
    assert(l.cross(m, true) == Result::Applied);
    assert(l.cross(m, true) == Result::AlreadyApplied);
    Move conflict = m; conflict.to = 6;
    assert(l.cross(conflict, true) == Result::Rejected);
    assert(l.traces.size() == 1 && l.populations.at(1).individuals.at(101).region == 5);
    assert(!l.recordFeeding(11, 1, 101, false));
    assert(l.recordFeeding(11, 1, 101, true));
    assert(l.recordDeath(12, 1, 101));
    assert(!l.recordDeath(13, 1, 101));
    assert(l.setExpanded(1, false));
    Ledger restored = l;
    assert(restored.setExpanded(1, true));
    assert(restored.living(1) == 1);
    assert(restored.recordDeath(13, 1, 102));
    assert(restored.extinct(1));
    assert(restored.setExpanded(1, false) && restored.setExpanded(1, true));
    assert(restored.living(1) == 0 && restored.traces.back().kind == TraceKind::Remains);
    assert(!restored.addIndividual(1, 103, 4, 0, 0));
    assert(restored.cross({14, 1, 101, 5, 4, 0, 0}, true) == Result::Rejected);
    assert(restored.cross({15, 1, 101, 5, 4, std::numeric_limits<double>::infinity(), 0}, true) == Result::Rejected);
}
