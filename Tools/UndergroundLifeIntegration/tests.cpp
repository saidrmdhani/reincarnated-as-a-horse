#include "Features/Strata/CoreExposure.h"
#include "Features/ConnectedCaves/ConnectedCaves.h"
#include "Features/InheritedBodies/InheritedBodies.h"
#include "Features/PopulationMotion/PopulationMotion.h"
#include "Features/LearnedBehaviour/PopulationEvidence.h"
#include <cassert>

int main()
{
    planet::World world(73, 1, 0);
    const auto direction = world.grid.points[0];
    const auto core = strata::core::Column(world, direction).at(120, true);
    const auto cave = connectedcaves::sample(world, direction, 120);
    assert(cave.valid && cave.inVoid == core.material.voidSpace);
    assert(cave.saturated == core.material.saturated);
    assert(cave.discharge == core.material.discharge);

    auto& cell = world.cells[0];
    cell.h = 1; cell.herd = 1; cell.grazers.genes = 3;
    cell.grazers.culture.origin = 17;
    const auto body = inheritedbodies::sample(cell);
    const auto aggregate = populationmotion::observe(cell);
    assert(body.present && body.origin == aggregate.origin && body.genes == aggregate.genes);
}
