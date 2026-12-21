#pragma once

// Explicit population observations. This ledger does not manufacture animals
// from planet::Cell::herd: the planet simulation stores aggregate density and
// does not establish individual identities, gait, predators, or learned acts.
// Callers own persistence and replication of the complete ledger on authority.
#include "../Planet/World.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <vector>

namespace populationmotion {
using Id = std::uint64_t;

// Read aggregate evidence without turning density into individual identities.
// This is a snapshot, not a live link or a transfer of population mass.
struct AggregateObservation {
    double grazerDensity = 0, predatorDensity = 0, forage = 0, water = 0;
    int origin = 0, genes = 0;
};
inline AggregateObservation observe(const planet::Cell& cell) {
    return {cell.herd, cell.hunters, cell.plants, cell.water,
            cell.grazers.culture.origin, cell.grazers.genes};
}

enum class TraceKind { Track, Feeding, Remains };
struct Trace {
    Id event = 0, population = 0, individual = 0;
    int region = 0;
    double x = 0, y = 0;
    TraceKind kind = TraceKind::Track;
};
struct Individual {
    Id id = 0;
    int region = 0;
    double x = 0, y = 0;
    bool alive = true;
};
struct Population {
    Id id = 0;
    // A founding marker, not a complete ancestry tree or a species identity.
    int origin = 0, genes = 0;
    bool expanded = false, sealed = false;
    std::map<Id, Individual> individuals;
};
struct Move {
    Id event = 0, population = 0, individual = 0;
    int from = 0, to = 0;
    double x = 0, y = 0;
    bool operator==(const Move&) const = default;
};
enum class Result { Applied, AlreadyApplied, Rejected };

// Region boundaries and traversability are supplied by the world owner. A
// caller must validate adjacency and contact before asking to cross a boundary.
struct Ledger {
    std::map<Id, Population> populations;
    std::vector<Trace> traces;
    std::map<Id, Move> crossings;
    std::set<Id> usedEvents;

    bool addPopulation(Id id, int origin, int genes) {
        if (!id || populations.count(id)) return false;
        Population p;
        p.id = id; p.origin = origin; p.genes = genes;
        populations.emplace(id, p);
        return true;
    }
    bool addIndividual(Id population, Id individual, int region, double x, double y) {
        auto p = populations.find(population);
        if (p == populations.end() || p->second.sealed || !individual || !std::isfinite(x) || !std::isfinite(y)) return false;
        // An individual can belong to exactly one population, even after death.
        for (const auto& entry : populations)
            if (entry.second.individuals.count(individual)) return false;
        return p->second.individuals.emplace(individual, Individual{individual, region, x, y, true}).second;
    }
    bool setExpanded(Id population, bool expanded) {
        auto p = populations.find(population);
        if (p == populations.end()) return false;
        // Initial explicit membership is fixed once the population is activated.
        // Births require a separately evidenced operation, not re-expansion.
        p->second.sealed = true;
        p->second.expanded = expanded;
        return true;
    }
    std::size_t living(Id population) const {
        auto p = populations.find(population);
        if (p == populations.end()) return 0;
        return std::count_if(p->second.individuals.begin(), p->second.individuals.end(),
                             [](const auto& entry) { return entry.second.alive; });
    }
    bool extinct(Id population) const {
        auto p = populations.find(population);
        return p != populations.end() && p->second.sealed && living(population) == 0;
    }
    Result cross(const Move& move, bool connectedAndTraversable) {
        auto previous = crossings.find(move.event);
        if (previous != crossings.end()) return previous->second == move ? Result::AlreadyApplied : Result::Rejected;
        if (!move.event || usedEvents.count(move.event) || !connectedAndTraversable || move.from == move.to ||
            !std::isfinite(move.x) || !std::isfinite(move.y)) return Result::Rejected;
        auto p = populations.find(move.population);
        if (p == populations.end()) return Result::Rejected;
        auto a = p->second.individuals.find(move.individual);
        if (a == p->second.individuals.end() || !a->second.alive || a->second.region != move.from) return Result::Rejected;
        a->second.region = move.to; a->second.x = move.x; a->second.y = move.y;
        crossings.emplace(move.event, move);
        usedEvents.insert(move.event);
        traces.push_back({move.event, move.population, move.individual, move.to, move.x, move.y, TraceKind::Track});
        return Result::Applied;
    }
    bool recordFeeding(Id event, Id population, Id individual, bool forageAvailable) {
        auto p = populations.find(population);
        if (!event || usedEvents.count(event) || !forageAvailable || p == populations.end()) return false;
        auto a = p->second.individuals.find(individual);
        if (a == p->second.individuals.end() || !a->second.alive) return false;
        usedEvents.insert(event);
        traces.push_back({event, population, individual, a->second.region, a->second.x, a->second.y, TraceKind::Feeding});
        return true;
    }
    bool recordDeath(Id event, Id population, Id individual) {
        auto p = populations.find(population);
        if (!event || usedEvents.count(event) || p == populations.end()) return false;
        auto a = p->second.individuals.find(individual);
        if (a == p->second.individuals.end() || !a->second.alive) return false;
        a->second.alive = false;
        usedEvents.insert(event);
        traces.push_back({event, population, individual, a->second.region, a->second.x, a->second.y, TraceKind::Remains});
        return true;
    }
};
} // namespace populationmotion
