#pragma once
#include "LearnedBehaviour.h"
#include "../PopulationMotion/PopulationMotion.h"

namespace learnedbehaviour {
// Use only when an authoritative simulation has actually observed the event.
// Presence in the motion ledger is necessary but does not prove learning or
// construction. Environmental losses may be recorded after all animals die.
inline bool recordObserved(Ledger& evidence, const populationmotion::Ledger& motion, const Event& event) {
    if (event.kind == Kind::Learned || event.kind == Kind::Constructed) {
        auto p = motion.populations.find(event.population);
        if (p == motion.populations.end()) return false;
        auto i = p->second.individuals.find(event.individual);
        if (i == p->second.individuals.end() || !i->second.alive || i->second.region != event.cell) return false;
        if (event.kind == Kind::Constructed && (event.x != i->second.x || event.y != i->second.y)) return false;
    }
    return evidence.record(event);
}
} // namespace learnedbehaviour
