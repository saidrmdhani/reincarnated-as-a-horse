#include "../../Source/HorseGame/Features/LearnedBehaviour/ControlledBehaviour.h"
#include <cassert>
using namespace learnedbehaviour;
int main() {
    Ledger world;
    ControlledBehaviour experiment;
    auto append = [&](const populationmotion::Ledger& motion, const Event& e) {
        return recordObserved(world, motion, e);
    };
    assert(world.objects().empty());
    assert(experiment.step(world, append));
    assert(experiment.materialHeld && !experiment.learned && world.history().empty());
    assert(!experiment.step(world, [](const auto&, const auto&) { return false; }));
    assert(experiment.materialHeld && !experiment.learned && world.history().empty());
    assert(experiment.step(world, append));
    assert(experiment.learned && !experiment.materialHeld && world.history().size() == 1);
    assert(!experiment.step(world, [](const auto&, const auto&) { return false; }));
    assert(experiment.material == 1 && !experiment.built);
    assert(experiment.step(world, append));
    assert(experiment.material == 0 && experiment.present());
    assert(world.object(ControlledBehaviour::ObjectId)->present);
    Ledger reloaded;
    assert(reloaded.load(world.save()));
    ControlledBehaviour restored;
    assert(restored.restore(reloaded));
    assert(restored.learned && restored.present() && restored.material == 0);
    auto afterReload = [&](const populationmotion::Ledger& motion, const Event& e) {
        return recordObserved(reloaded, motion, e);
    };
    assert(restored.destroy(reloaded, afterReload));
    assert(!restored.destroy(reloaded, afterReload));
    assert(!restored.present());
    Ledger lost;
    assert(lost.load(reloaded.save()));
    ControlledBehaviour afterLoss;
    assert(afterLoss.restore(lost));
    assert(!afterLoss.present() && afterLoss.built && afterLoss.lost && afterLoss.material == 0);
    assert(afterLoss.step(lost, [&](const auto&, const auto&) { assert(false); return false; }));
}
