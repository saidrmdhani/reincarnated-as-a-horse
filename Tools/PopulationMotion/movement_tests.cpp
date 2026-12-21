#include "PopulationMovement.h"
#include "PopulationJournal.h"
#include <cassert>
using namespace populationmotion;
int main() {
    planet::World world(73,0,0);
    const int source = 0, dest = world.grid.links[source][0];
    for (auto& cell : world.cells) { cell.h = -1; cell.plants = 0; }
    world.cells[source].h = world.cells[dest].h = 100;
    world.cells[source].plants = .2; world.cells[dest].plants = .8;
    world.cells[source].herd = .02;
    Handoff h;
    assert(h.ledger.addPopulation(1,7,3));
    assert(h.ledger.addIndividual(1,101,source,.2,.3));
    assert(h.ledger.addIndividual(1,102,source,.3,.4));
    assert(h.ledger.setExpanded(1,true));
    const Event reserve1{11,1,101,0,source,source,0,0,EventKind::Reserve};
    const Event reserve2{12,1,102,0,source,source,0,0,EventKind::Reserve};
    assert(h.apply(world,reserve1) == Result::Applied);
    assert(h.apply(world,reserve2) == Result::Applied);
    auto open = [](int, int) { return true; };
    auto closed = [](int, int) { return false; };
    Event first, repeat, local;
    assert(planMovement(world,h,1,101,open,first) == PlanResult::Ready);
    assert(planMovement(world,h,1,101,open,repeat) == PlanResult::Ready);
    assert(first == repeat && first.kind == EventKind::Cross && first.to == dest);
    assert(planMovement(world,h,1,102,closed,local) == PlanResult::Ready);
    assert(local.kind == EventKind::LocalMove && local.to == source);
    assert(h.apply(world,first) == Result::Applied);
    assert(planMovement(world,h,1,101,open,repeat) == PlanResult::AlreadyApplied);
    assert(h.apply(world,first) == Result::AlreadyApplied);
    const Event secondCross{23,1,101,0,dest,source,.2,.3,EventKind::Cross};
    assert(h.apply(world,secondCross) == Result::Rejected);
    assert(h.apply(world,local) == Result::Applied);
    assert(planMovement(world,h,1,102,open,repeat) == PlanResult::AlreadyApplied);
    assert(h.ledger.populations.at(1).individuals.at(101).region == dest);
    assert(h.ledger.populations.at(1).individuals.at(102).region == source);
    const Event release{20,1,101,0,dest,dest,0,0,EventKind::Release};
    const Event death{21,1,102,0,source,source,0,0,EventKind::Death};
    assert(h.apply(world,release) == Result::Applied);
    assert(h.apply(world,death) == Result::Applied);
    assert(planMovement(world,h,1,101,open,repeat) == PlanResult::Ineligible);
    assert(planMovement(world,h,1,102,open,repeat) == PlanResult::Ineligible);
    Journal journal;
    journal.site = source;
    journal.populations.push_back({1,7,3,{{101,source,.2,.3},{102,source,.3,.4}}});
    journal.events = {reserve1,reserve2,first,local,release,death};
    std::string encoded;
    Journal decoded;
    assert(encodeJournal(journal,encoded) && decodeJournal(encoded,decoded));
    planet::World baseline(73,0,0);
    for (auto& cell : baseline.cells) { cell.h = -1; cell.plants = 0; }
    baseline.cells[source].h = baseline.cells[dest].h = 100;
    baseline.cells[source].plants = .2; baseline.cells[dest].plants = .8;
    baseline.cells[source].herd = .02;
    Handoff replayed;
    assert(restoreJournal(baseline,replayed,decoded));
    assert(replayed.ledger.populations.at(1).individuals.at(102).x == local.x);
    assert(replayed.ledger.populations.at(1).individuals.at(101).region == dest);
}
