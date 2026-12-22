// Rules and pose for Source/HorseGame/Features/ActNatural/Natural.h.
#include "horsetest.h"
#include "Features/ActNatural/Natural.h"

#include <fstream>
#include <sstream>

using namespace actnatural;

namespace
{
std::vector<Joint> naqeeb()
{
    std::ifstream in("Tools/DateGrove/rest-pose.txt");
    std::vector<Joint> rest;
    for (std::string line; std::getline(in, line);)
    {
        Joint j;
        std::istringstream row(line);
        if (line.empty() || line[0] == '#' || !(row >> j.name >> j.parent >> j.at.x >> j.at.y >> j.at.z))
            continue;
        rest.push_back(j);
    }
    return rest;
}

// From the Head joint to the lips at rest, measured on the model for Tools/DateGrove.
constexpr Vec kLips{-27.6, 0, -36};

Vec lips(const std::vector<Joint>& rest, const std::vector<BoneTurn>& turns)
{
    std::vector<Quat> whole(rest.size());
    std::vector<Vec> at(rest.size());
    for (size_t b = 0; b < rest.size(); ++b)
    {
        at[b] = rest[b].at;
        if (const int up = rest[b].parent; up >= 0)
        {
            whole[b] = whole[size_t(up)];
            at[b] = at[size_t(up)] + whole[size_t(up)].turn(rest[b].at - rest[size_t(up)].at);
        }
        for (const auto& t : turns)
            if (t.joint == int(b))
                whole[b] = t.turn * whole[b], at[b] = at[b] + t.shift;
        if (rest[b].name == "Head")
            return at[b] + whole[b].turn(kLips);
    }
    return {};
}

Body anyBody(ht::Gen& g)
{
    Body b;
    b.speed = g.range(0, 900);
    b.grounded = g.chance(.7);
    b.down = g.chance(.15);
    b.carried = g.chance(.15);
    b.holding = g.chance(.3);
    b.calling = g.chance(.15);
    b.kicking = g.chance(.15);
    return b;
}
bool same(const std::vector<BoneTurn>& a, const std::vector<BoneTurn>& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].joint != b[i].joint || a[i].turn.x != b[i].turn.x || a[i].turn.y != b[i].turn.y ||
            a[i].turn.z != b[i].turn.z || a[i].turn.w != b[i].turn.w)
            return false;
    return true;
}
} // namespace

PROPERTY(aCollapsedCarriedOrFallingHorseCannotStart, 2000)
{
    const Body b = anyBody(g);
    State s;
    const Refusal r = press(s, b, 5);
    const bool blocked = b.down || b.carried || !b.grounded || b.calling || b.kicking;
    CHECK((r != Refusal::None) == blocked);
    CHECK((s.act == Act::Idle) == blocked);
}

TEST(aHeldItemIsNoReasonToRefuse)
{
    Body b;
    b.holding = true;
    State s;
    CHECK(press(s, b, 1) == Refusal::None);
}

PROPERTY(aSecondPressAlwaysEndsIt, 500)
{
    State s{g.chance(.5) ? Act::Braking : Act::Grazing, 3};
    CHECK(press(s, anyBody(g), 9) == Refusal::None);
    CHECK((s == State{Act::Idle, 9}));
}

PROPERTY(aHorseOnlyGrazesStandingStillWithAnEmptyMouth, 2000)
{
    const Body b = anyBody(g);
    State s{g.chance(.5) ? Act::Braking : Act::Grazing, 0};
    const Act before = s.act;
    step(s, b, g.range(0, 5));
    if (s.act == Act::Grazing)
    {
        CHECK(b.grounded && !b.down && !b.carried && !b.holding && !b.calling && !b.kicking);
        CHECK(b.speed <= (before == Act::Grazing ? kShoved : kStopped));
    }
}

TEST(aGallopStopsThenGrazes)
{
    State s;
    Body b;
    b.speed = 900;
    CHECK(press(s, b, 0) == Refusal::None);
    double t = 0;
    for (; t < 2 && s.act == Act::Braking; t += 1 / 60., b.speed = std::max(0., b.speed - 800 / 60.))
        step(s, b, t);
    CHECK(s.act == Act::Grazing);
    CHECK(s.since > 1 && s.since < 1.3);
}

TEST(aHorseThatCannotStopGivesUp)
{
    State s{Act::Braking, 0};
    Body b;
    b.speed = 200;
    step(s, b, kBrakeSeconds - .01);
    CHECK(s.act == Act::Braking);
    step(s, b, kBrakeSeconds + .01);
    CHECK(s.act == Act::Idle);
}

TEST(aBumpWhileBrakingIsForgivenButTheHorseMustLand)
{
    State s{Act::Braking, 0};
    Body b;
    b.grounded = false;
    step(s, b, .5);
    CHECK(s.act == Act::Braking);
    b.grounded = true;
    step(s, b, .6);
    CHECK(s.act == Act::Grazing);
}

TEST(aShoveOrAFallEndsGrazing)
{
    Body shoved, fallen;
    shoved.speed = kShoved + 1;
    fallen.grounded = false;
    for (const Body& b : {shoved, fallen})
    {
        State s{Act::Grazing, 0};
        step(s, b, 2);
        CHECK((s == State{Act::Idle, 2}));
    }
}

PROPERTY(theHeadFollowsSmoothlyAndALateJoinerSeesItDown, 500)
{
    const double hz = g.range(20, 240), late = g.range(kLowerSeconds, 60);
    const State s{Act::Grazing, 10};
    CHECK(follow(0, s, 10 + late, 1 / hz) == 1);
    double down = 0;
    for (double t = 0; t < 1.5; t += 1 / hz)
    {
        const double next = follow(down, s, 10 + t, 1 / hz);
        CHECK(next >= down && next - down <= 1 / hz / kLowerSeconds + 1e-9);
        down = next;
    }
    CHECK(down > .99);
    for (double t = 0; t < kRaiseSeconds + 2 / hz; t += 1 / hz)
        down = follow(down, {Act::Idle, 12}, 12 + t, 1 / hz);
    CHECK(down == 0);
}

PROPERTY(theHeadNeverSnapsWhenGrazingEnds, 300)
{
    Poser poser;
    CHECK(poser.setup(naqeeb()));
    const double end = g.range(2, 60), dt = 1 / 120.;
    Head head;
    State s{Act::Grazing, 0};
    head.step(s, end - dt, dt);
    Vec before = lips(poser.rest(), poser.pose(head.down, end - dt - head.since));
    s = {Act::Idle, end};
    for (double now = end; head.down > 0; now += dt)
    {
        head.step(s, now, dt);
        const Vec at = lips(poser.rest(), poser.pose(head.down, now - head.since));
        CHECK(length(at - before) < 9);
        before = at;
    }
}

TEST(theLipsReachTheGrassAndNeverEnterTheGround)
{
    Poser poser;
    CHECK(poser.setup(naqeeb()));
    double lowest = 1e9, highest = -1e9;
    for (double down = .01; down <= 1; down += .01)
        for (double age = 0; age < 30; age += .11)
        {
            const Vec at = lips(poser.rest(), poser.pose(down, age));
            lowest = std::min(lowest, at.z);
            if (down > .995)
                highest = std::max(highest, at.z);
        }
    ht::note("lips lowest %.1f cm, highest while grazing %.1f cm", lowest, highest);
    CHECK(lowest > 2);
    CHECK(highest < 25);
}

PROPERTY(horsesThatBeganTogetherMoveTogetherAndALateOneDoesNot, 200)
{
    Poser a, b;
    CHECK(a.setup(naqeeb()) && b.setup(naqeeb()));
    const double age = g.range(2, 60);
    CHECK(same(a.pose(1, age), b.pose(1, age)));
    CHECK(!same(a.pose(1, age), b.pose(1, age - 1.5)));
}

TEST(thePoseLeavesTheLegsAndTrunkToTheRide)
{
    Poser poser;
    CHECK(poser.setup(naqeeb()));
    CHECK(poser.pose(0, 5).empty());
    for (const auto& t : poser.pose(1, 5))
    {
        const std::string& name = poser.rest()[size_t(t.joint)].name;
        CHECK(name == "Neck" || name == "Poll" || name == "Head" || name == "Ear_L" || name == "Ear_R");
        CHECK(t.still == 0);
    }
}

TEST(aModelWithoutAHeadIsLeftAlone)
{
    auto rest = naqeeb();
    for (auto& j : rest)
        if (j.name == "Head")
            j.name = "Skull";
    Poser poser;
    CHECK(!poser.setup(rest));
    CHECK(poser.pose(1, 5).empty());
}

HORSETEST_MAIN()
