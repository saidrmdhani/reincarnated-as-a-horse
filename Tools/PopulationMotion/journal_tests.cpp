#include "PopulationJournal.h"
#include <cassert>
#include <cmath>
#include <limits>
using namespace populationmotion;
int main() {
    planet::World base(73,0,0);
    const int a = 0, b = base.grid.links[a][0];
    base.cells[a].h = base.cells[b].h = 100;
    base.cells[a].herd = .025;
    Journal j;
    j.site = a;
    j.targetStep = 0;
    j.populations.push_back({1,7,3,{{101,a,.123456789012345,0},{102,a,0,0}}});
    j.events = {{11,1,101,0,a,a,0,0,EventKind::Reserve},
                {12,1,102,0,a,a,0,0,EventKind::Reserve},
                {13,1,101,0,a,b,.3,.4,EventKind::Cross},
                {14,1,101,0,b,b,.3,.4,EventKind::Release},
                {15,1,102,0,a,a,0,0,EventKind::Death}};
    std::string text;
    assert(encodeJournal(j,text));
    Journal decoded;
    assert(decodeJournal(text,decoded));
    assert(decoded.populations[0].members[0].x == j.populations[0].members[0].x);
    std::string again;
    assert(encodeJournal(decoded,again) && text == again);
    auto result = base;
    Handoff h;
    assert(restoreJournal(result,h,decoded));
    assert(std::abs(result.cells[a].herd - .005) < 1e-12);
    assert(std::abs(result.cells[b].herd - .01) < 1e-12);
    assert(h.ledger.living(1) == 1 && h.ledger.populations.at(1).individuals.at(101).region == b);
    auto advancedJournal = j;
    advancedJournal.targetStep = 1;
    auto advanced = base;
    Handoff advancedHandoff;
    assert(restoreJournal(advanced,advancedHandoff,advancedJournal));
    auto manual = result;
    planet::advanceAtlasStep(manual,a);
    assert(advanced.step == 1 && advanced.cells[a].herd == manual.cells[a].herd);
    assert(advanced.cells[a].plants == manual.cells[a].plants);
    auto invalid = j;
    invalid.events.erase(invalid.events.begin()+1); // Member 102 never reserved.
    auto clean = base;
    Handoff untouched;
    assert(untouched.ledger.addPopulation(99,1,1));
    assert(!restoreJournal(clean,untouched,invalid));
    assert(clean.cells[a].herd == base.cells[a].herd && untouched.ledger.populations.count(99));
    invalid = j; invalid.events[2].to = a; // Not a crossing.
    assert(!restoreJournal(clean,untouched,invalid));
    assert(clean.cells[a].herd == base.cells[a].herd && untouched.ledger.populations.count(99));
    invalid = j; invalid.events[1].id = invalid.events[0].id;
    assert(!encodeJournal(invalid,again));
    invalid = j; invalid.populations[0].members[1].id = 101;
    assert(!encodeJournal(invalid,again));
    invalid = j; invalid.populations[0].members[0].x = std::numeric_limits<double>::quiet_NaN();
    assert(!encodeJournal(invalid,again));
    invalid = j; invalid.targetStep = kJournalMaxAdvance + 1;
    assert(!restoreJournal(clean,untouched,invalid));
    assert(!decodeJournal(text + " junk",decoded));
    assert(!decodeJournal("HORSE_POPULATION 2 0 0 0 0",decoded));
    assert(!decodeJournal("HORSE_POPULATION 1 0 0 18446744073709551615 0",decoded));
    assert(!decodeJournal("HORSE_POPULATION 1 0 0 1 0 -1 0 0 0",decoded));
    assert(!decodeJournal(text.substr(0, text.size()/2),decoded));
    assert(!decodeJournal(std::string(kJournalMaxBytes+1,' '),decoded));
}
