#pragma once
#include "PopulationMotion.h"
#include "../Planet/Region.h"
#include <map>
#include <vector>

namespace populationmotion {
// A member stands for one hundredth of a density unit, matching planet::Patch.
// Individuals are simulated representatives, never historical observations.
inline constexpr double kIndividualDensity = .01;
enum class EventKind { Reserve, Cross, Death, Release, LocalMove };
struct Event {
    Id id = 0, population = 0, individual = 0;
    int step = 0, from = 0, to = 0;
    double x = 0, y = 0;
    EventKind kind = EventKind::Reserve;
    bool operator==(const Event&) const = default;
};

// Holds mass outside the aggregate until it is released or dies. The owner
// must persist this state and the atlas in one atomic journal/transaction.
struct Handoff {
    Ledger ledger;
    std::map<Id, Id> held; // individual -> population
    std::map<Id, Event> applied;
    std::map<Id, int> lastMovedStep;

    Result apply(planet::World& world, const Event& event) {
        const auto old = applied.find(event.id);
        if (old != applied.end()) return old->second == event ? Result::AlreadyApplied : Result::Rejected;
        if (!event.id || event.step != world.step || !std::isfinite(event.x) || !std::isfinite(event.y)) return Result::Rejected;
        auto p = ledger.populations.find(event.population);
        if (p == ledger.populations.end()) return Result::Rejected;
        auto a = p->second.individuals.find(event.individual);
        if (a == p->second.individuals.end() || !a->second.alive || a->second.region != event.from ||
            event.from < 0 || event.from >= world.size()) return Result::Rejected;
        const auto owned = held.find(event.individual);
        switch (event.kind) {
        case EventKind::Reserve: {
            if (owned != held.end() || event.to != event.from) return Result::Rejected;
            auto& density = world.cells[event.from].herd;
            if (!std::isfinite(density) || density < kIndividualDensity) return Result::Rejected;
            density -= kIndividualDensity;
            held.emplace(event.individual, event.population);
            break;
        }
        case EventKind::Cross: {
            const auto moved = lastMovedStep.find(event.individual);
            if (moved != lastMovedStep.end() && moved->second == event.step) return Result::Rejected;
            if (owned == held.end() || owned->second != event.population || event.to < 0 || event.to >= world.size() ||
                world.cells[event.to].h <= 0) return Result::Rejected;
            const auto& links = world.grid.links[event.from];
            if (std::find(links.begin(), links.end(), event.to) == links.end()) return Result::Rejected;
            const Move move{event.id, event.population, event.individual, event.from, event.to, event.x, event.y};
            if (ledger.cross(move, true) != Result::Applied) return Result::Rejected;
            lastMovedStep[event.individual] = event.step;
            break;
        }
        case EventKind::LocalMove: {
            const auto moved = lastMovedStep.find(event.individual);
            if (moved != lastMovedStep.end() && moved->second == event.step) return Result::Rejected;
            if (owned == held.end() || owned->second != event.population || event.to != event.from ||
                ledger.usedEvents.count(event.id)) return Result::Rejected;
            a->second.x = event.x;
            a->second.y = event.y;
            ledger.usedEvents.insert(event.id);
            ledger.traces.push_back({event.id, event.population, event.individual, event.from,
                                     event.x, event.y, TraceKind::Track});
            lastMovedStep[event.individual] = event.step;
            break;
        }
        case EventKind::Death:
            if (owned == held.end() || owned->second != event.population || event.to != event.from ||
                !ledger.recordDeath(event.id, event.population, event.individual)) return Result::Rejected;
            held.erase(owned);
            break;
        case EventKind::Release: {
            if (owned == held.end() || owned->second != event.population || event.to != event.from) return Result::Rejected;
            auto& density = world.cells[event.from].herd;
            if (!std::isfinite(density) || density < 0 || !std::isfinite(density + kIndividualDensity)) return Result::Rejected;
            density += kIndividualDensity;
            held.erase(owned);
            break;
        }
        default: return Result::Rejected;
        }
        applied.emplace(event.id, event);
        return Result::Applied;
    }
};

// Events must be sorted by step, in original authority order within each step.
// Apply to copies so a bad or truncated journal never partially changes output.
template <class Advance>
inline bool replayWith(planet::World& world, Handoff& handoff, const std::vector<Event>& events, int targetStep, Advance advance) {
    if (targetStep < world.step) return false;
    planet::World nextWorld = world;
    Handoff nextHandoff = handoff;
    auto advanceOne = [&]() {
        const int oldStep = nextWorld.step;
        advance(nextWorld);
        return nextWorld.step == oldStep + 1;
    };
    for (const auto& event : events) {
        if (event.step < nextWorld.step || event.step > targetStep) return false;
        while (nextWorld.step < event.step) if (!advanceOne()) return false;
        if (nextHandoff.apply(nextWorld, event) != Result::Applied) return false;
    }
    while (nextWorld.step < targetStep) if (!advanceOne()) return false;
    world = std::move(nextWorld);
    handoff = std::move(nextHandoff);
    return true;
}
// A bare planet::World only; this omits atlas-local Patch processing.
inline bool replayBareWorld(planet::World& world, Handoff& handoff, const std::vector<Event>& events, int targetStep) {
    return replayWith(world, handoff, events, targetStep, [](planet::World& w) { w.tick(); });
}

inline bool replayAtlas(planet::World& world, Handoff& handoff, const std::vector<Event>& events, int targetStep, int site) {
    if (site < -1 || site >= world.size()) return false;
    return replayWith(world, handoff, events, targetStep, [site](planet::World& w) { planet::advanceAtlasStep(w, site); });
}
} // namespace populationmotion
