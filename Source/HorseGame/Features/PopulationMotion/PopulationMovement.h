#pragma once
#include "PopulationHandoff.h"

namespace populationmotion {
// These coordinates are dimensionless within a coarse cell, not gameplay
// transforms or evidence of a specific gait. Contact is a caller concern.
enum class PlanResult { Ready, AlreadyApplied, Ineligible, IdCollision };

inline Id movementMix(Id x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}
// Stable within a journal. The handoff verifies collisions instead of assuming
// that a 64-bit derived ID can never collide with another event.
inline Id movementEventId(Id population, Id individual, int step) {
    const Id id = movementMix(movementMix(population) ^ movementMix(individual) ^
                              movementMix(static_cast<Id>(step)) ^ 0x8a4291da63a12c15ULL);
    return id ? id : 1;
}

// Pure proposal: persist the resulting event atomically with atlas state
// before publishing its application. canTraverse must be deterministic for a
// given snapshot; it may reject an otherwise adjacent land edge.
template<class Traversable>
inline PlanResult planMovement(const planet::World& world, const Handoff& handoff,
                               Id population, Id individual, Traversable canTraverse, Event& output) {
    if (world.step < 0) return PlanResult::Ineligible;
    const auto p = handoff.ledger.populations.find(population);
    if (p == handoff.ledger.populations.end()) return PlanResult::Ineligible;
    const auto a = p->second.individuals.find(individual);
    const auto held = handoff.held.find(individual);
    if (a == p->second.individuals.end() || !a->second.alive || held == handoff.held.end() ||
        held->second != population || a->second.region < 0 || a->second.region >= world.size() ||
        !std::isfinite(a->second.x) || !std::isfinite(a->second.y)) return PlanResult::Ineligible;
    const Id id = movementEventId(population, individual, world.step);
    const auto previous = handoff.applied.find(id);
    if (previous != handoff.applied.end()) {
        const auto& event = previous->second;
        if (event.population == population && event.individual == individual && event.step == world.step &&
            (event.kind == EventKind::Cross || event.kind == EventKind::LocalMove)) return PlanResult::AlreadyApplied;
        return PlanResult::IdCollision;
    }
    if (handoff.ledger.usedEvents.count(id)) return PlanResult::IdCollision;
    const auto lastMove = handoff.lastMovedStep.find(individual);
    if (lastMove != handoff.lastMovedStep.end() && lastMove->second == world.step) return PlanResult::AlreadyApplied;
    const int source = a->second.region;
    const auto& cell = world.cells[source];
    if (!(cell.h > 0) || !std::isfinite(cell.plants)) return PlanResult::Ineligible;
    int best = source;
    double bestForage = cell.plants;
    for (int candidate : world.grid.links[source]) {
        if (candidate < 0 || candidate >= world.size()) continue;
        const auto& other = world.cells[candidate];
        if (!(other.h > 0) || !std::isfinite(other.plants) || !canTraverse(source, candidate)) continue;
        if (other.plants > bestForage || (best != source && other.plants == bestForage && candidate < best)) {
            best = candidate;
            bestForage = other.plants;
        }
    }
    Event event;
    event.id = id; event.population = population; event.individual = individual;
    event.step = world.step; event.from = source; event.to = best;
    if (best != source) {
        // Abstract centre of destination; no claim of a physical crossing path.
        event.x = .5; event.y = .5; event.kind = EventKind::Cross;
    } else {
        const Id direction = movementMix(id ^ 0x334959db41bda087ULL);
        const double dx = direction & 1 ? .05 : -.05;
        const double dy = direction & 2 ? .05 : -.05;
        event.x = std::clamp(a->second.x + dx, 0., 1.);
        event.y = std::clamp(a->second.y + dy, 0., 1.);
        event.kind = EventKind::LocalMove;
    }
    output = event;
    return PlanResult::Ready;
}
} // namespace populationmotion
