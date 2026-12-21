#include "PopulationHandoff.h"
#include <cassert>
#include <cmath>
using namespace populationmotion;
int main() {
    planet::World world(73, 0, 0);
    const int a = 0, b = world.grid.links[a][0];
    world.cells[a].h = world.cells[b].h = 100;
    world.cells[a].herd = .025;
    Handoff h;
    assert(h.ledger.addPopulation(1, 7, 3));
    assert(h.ledger.addIndividual(1, 101, a, 0, 0));
    assert(h.ledger.addIndividual(1, 102, a, 0, 0));
    assert(h.ledger.setExpanded(1, true));
    auto initialWorld = world;
    auto initialHandoff = h;
    const Event reserve1{11,1,101,0,a,a,0,0,EventKind::Reserve};
    const Event reserve2{12,1,102,0,a,a,0,0,EventKind::Reserve};
    const Event move{13,1,101,0,a,b,.3,.4,EventKind::Cross};
    const Event release{14,1,101,0,b,b,.3,.4,EventKind::Release};
    const Event death{15,1,102,0,a,a,0,0,EventKind::Death};
    assert(h.apply(world, reserve1) == Result::Applied);
    assert(h.apply(world, reserve1) == Result::AlreadyApplied);
    assert(h.apply(world, reserve2) == Result::Applied);
    assert(std::abs(world.cells[a].herd - .005) < 1e-12);
    auto wrong = move; wrong.id = 99; wrong.from = b;
    assert(h.apply(world, wrong) == Result::Rejected);
    world.cells[b].h = -1;
    assert(h.apply(world, move) == Result::Rejected);
    world.cells[b].h = 100;
    assert(h.apply(world, move) == Result::Applied);
    assert(h.apply(world, release) == Result::Applied);
    assert(h.apply(world, death) == Result::Applied);
    assert(std::abs(world.cells[b].herd - .01) < 1e-12);
    assert(h.held.empty() && h.ledger.living(1) == 1);
    assert(h.apply(world, death) == Result::AlreadyApplied);
    const std::vector<Event> journal{reserve1,reserve2,move,release,death};
    auto replayWorld = initialWorld;
    auto replayHandoff = initialHandoff;
    assert(replayAtlas(replayWorld,replayHandoff,journal,0,a));
    assert(replayWorld.cells[a].herd == world.cells[a].herd);
    assert(replayWorld.cells[b].herd == world.cells[b].herd);
    assert(replayHandoff.ledger.populations.at(1).individuals.at(101).region == b);
    assert(replayHandoff.ledger.living(1) == 1);
    auto invalid = journal;
    invalid.push_back(wrong);
    auto cleanWorld = initialWorld;
    auto cleanHandoff = initialHandoff;
    assert(!replayAtlas(cleanWorld,cleanHandoff,invalid,0,a));
    assert(cleanWorld.cells[a].herd == initialWorld.cells[a].herd && cleanHandoff.applied.empty());
    auto atlasWorld = initialWorld;
    auto atlasState = initialHandoff;
    auto manualWorld = initialWorld;
    auto manualState = initialHandoff;
    assert(manualState.apply(manualWorld,reserve1) == Result::Applied);
    manualWorld.tick();
    {
        auto& cell = manualWorld.cells[a];
        planet::Patch patch(cell);
        patch.localMelt(cell.temp);
        patch.graze(manualWorld.seed, manualWorld.step);
    }
    assert(replayAtlas(atlasWorld,atlasState,{reserve1},1,a));
    assert(atlasWorld.step == manualWorld.step && atlasWorld.cells[a].herd == manualWorld.cells[a].herd);
    assert(atlasWorld.cells[a].water == manualWorld.cells[a].water);
    assert(atlasWorld.cells[a].plants == manualWorld.cells[a].plants);
    const Event again{16,1,101,0,b,b,0,0,EventKind::Reserve};
    const Event finalDeath{17,1,101,0,b,b,0,0,EventKind::Death};
    assert(h.apply(world,again) == Result::Applied);
    assert(h.apply(world,finalDeath) == Result::Applied);
    assert(h.ledger.extinct(1));
    assert(!h.ledger.addIndividual(1,103,a,0,0));
}
