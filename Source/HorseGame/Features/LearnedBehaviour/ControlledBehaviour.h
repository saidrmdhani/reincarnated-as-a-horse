#pragma once

#include "PopulationEvidence.h"
#include <cstdint>
#include <limits>

namespace learnedbehaviour {
// A deliberately controlled experiment, not a reconstruction of planet life.
// Its individual has explicit manipulation ability and one unit of material.
// It practices twice, learns a specific action, and consumes the material to
// build exactly one shelter. The caller commits each event to the authoritative
// journal before changing the experiment's durable state.
struct ControlledBehaviour {
    static constexpr Id PopulationId = 0xffffffffff000001ULL;
    static constexpr Id IndividualId = 0xffffffffff000002ULL;
    static constexpr Id ObjectId = 0xffffffffff000003ULL;
    populationmotion::Ledger motion;
    // The manipulator transfers its single material unit between ground and
    // hand during the trial. An unfinished trial is intentionally transient.
    bool materialHeld = false;
    bool learned = false, built = false, lost = false;
    int material = 1;

    ControlledBehaviour() {
        motion.addPopulation(PopulationId, 0, 0);
        motion.addIndividual(PopulationId, IndividualId, 0, 1200, 700);
        motion.setExpanded(PopulationId, true);
    }

    // Only the controlled population's own journal is reconstructed. Any
    // incompatible record using its reserved IDs makes the fixture refuse to run.
    bool restore(const Ledger& evidence) {
        ControlledBehaviour restored;
        for (const Event& e : evidence.history()) {
            if (e.population != PopulationId && e.individual != IndividualId && e.object != ObjectId) continue;
            if (e.population != PopulationId || e.cell != 0 || e.action != Action::BuildShelter) return false;
            switch (e.kind) {
            case Kind::Learned:
                if (e.individual != IndividualId || e.object || restored.learned) return false;
                restored.learned = true;
                break;
            case Kind::Constructed:
                if (!restored.learned || restored.built || e.individual != IndividualId || e.object != ObjectId ||
                    e.x != 1200 || e.y != 700 || e.z != 0) return false;
                restored.built = true;
                restored.material = 0;
                break;
            case Kind::Lost:
                if (!restored.built || restored.lost || e.object != ObjectId) return false;
                restored.lost = true;
                break;
            default: return false;
            }
        }
        *this = std::move(restored);
        return true;
    }

    bool present() const { return built && !lost; }

    // Submit must append exactly this observation to the authoritative journal
    // and return false if it cannot commit. A failed commit consumes no material.
    template<class Submit>
    bool step(const Ledger& evidence, Submit submit) {
        if (!learned) {
            if (material != 1) return false;
            if (!materialHeld) {
                materialHeld = true; // pick up the actual unit of material
                return true;
            }
            // Putting it down completes the controlled manipulation exercise.
            // Commit first, so a failed journal write leaves it in the hand.
            Event e{Kind::Learned, Action::BuildShelter, nextTick(evidence), PopulationId, IndividualId, 0, 0};
            if (!canAppend(evidence) || !submit(motion, e)) return false;
            materialHeld = false;
            learned = true;
        } else if (!built && material > 0) {
            Event e{Kind::Constructed, Action::BuildShelter, nextTick(evidence), PopulationId, IndividualId, ObjectId, 0, 1200, 700, 0};
            if (!canAppend(evidence) || !submit(motion, e)) return false;
            --material;
            built = true;
        }
        return true;
    }
    template<class Submit>
    bool destroy(const Ledger& evidence, Submit submit) {
        if (!present() || !canAppend(evidence)) return false;
        Event e{Kind::Lost, Action::BuildShelter, nextTick(evidence), PopulationId, 0, ObjectId, 0};
        if (!submit(motion, e)) return false;
        lost = true;
        return true;
    }
private:
    static bool canAppend(const Ledger& evidence) {
        return evidence.history().empty() || evidence.history().back().tick < std::numeric_limits<std::uint64_t>::max();
    }
    static std::uint64_t nextTick(const Ledger& evidence) {
        return evidence.history().empty() ? 1 : evidence.history().back().tick + std::uint64_t(canAppend(evidence));
    }
};
} // namespace learnedbehaviour
