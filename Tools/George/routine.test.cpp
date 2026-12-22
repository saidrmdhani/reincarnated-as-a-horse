// Rules for George's day: Source/HorseGame/Features/George/Routine.h. A small yard carries out his orders the way the server will.
#include "horsetest.h"
#include "Features/George/Routine.h"
#include <cstdio>

using namespace george;
using lowpoly::Vec;

namespace
{
const char* const kChoreNames[] = {"Wake", "Feed", "Apples", "Haul", "Fence", "Lunch", "Tidy", "Sleep"};
const char* const kActNames[] = {"Rest", "Rise", "Look", "Walk", "Take", "Put", "Pour", "Hammer", "Eat", "LieDown", "Wait", "GiveUp"};

double deg(double a, double b) { return std::fabs(wrap(a - b)); }
bool finite(Vec v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

// The yard as the server sees it: props, bodies and a George whose orders it carries out.
struct Yard
{
    Day day;
    Seen seen;
    double now = 1000, hz = 60;
    int carried = kNothing;
    std::vector<State> trail;
    std::vector<Order> orders;           // every order, in order
    std::vector<double> orderTimes;
    int bad = 0;                         // rule breaks seen by the yard itself
    const char* why = "";
    std::vector<std::pair<double, Chore>> chores; // when each chore began
    std::function<void(Yard&)> hook;     // runs before every tick

    explicit Yard(Chore first = Chore::Sleep)
    {
        for (int p = 0; p < kProps; ++p)
            seen.props[p].at = home(p) + Vec{0, 0, extent(p).z};
        day.trail = &trail;
        day.begin(now, first);
        chores.push_back({now, day.state.chore});
    }
    void fail(const char* what)
    {
        if (!bad)
            why = what;
        ++bad;
    }
    void apply(const Order& o)
    {
        orders.push_back(o), orderTimes.push_back(now);
        Seen::Thing& t = seen.props[o.prop];
        if (o.what == Order::Take)
        {
            if (t.held || carried != kNothing)
                fail("took a held prop or took with full hands");
            if (distance(place(day.state, now), t.at) > kArm + kSlack + 1)
                fail("took out of reach");
            carried = o.prop;
        }
        else
        {
            const bool night = isApple(o.prop) && day.state.chore == Chore::Wake;
            if (carried != o.prop && !night)
                fail("put a prop he did not carry");
            if (carried == o.prop)
                carried = kNothing;
            if (t.held)
                fail("ordered a held prop");
            t.at = o.at;
        }
    }
    void tick(double dt)
    {
        now += dt;
        if (hook)
            hook(*this);
        const Chore before = day.state.chore;
        const size_t known = trail.size();
        for (const Order& o : day.step(now, seen))
            apply(o);
        for (size_t i = known; i < trail.size(); ++i)
            if (trail[i].since > now + 1e-9 || trail[i].since < now - .25 - 1e-9)
                fail("an act began outside the last quarter second");
        for (auto& t : seen.props)
            t.lost = false;
        const State& s = day.state;
        if (s.chore != before)
            chores.push_back({s.since, s.chore});
        if (carried != s.carrying)
            fail("carrying does not match the orders");
        if (carried != kNothing)
            seen.props[carried].at = place(s, now) + Vec{0, 0, 60};
        const Vec p = place(s, now);
        if (!finite(p) || !finite(s.gaze) || !std::isfinite(s.yaw) || !std::isfinite(s.since))
            fail("not a number");
        if (distance(p, kYard) > kYardRadius + 300)
            fail("left the yard");
        const Act a = s.act;
        if (a != Act::Rest && a != Act::Rise && a != Act::LieDown)
            for (const Block& b : blocks())
                if (path::inside(b, -1, p))
                    fail("inside a block");
    }
    void run(double seconds)
    {
        const double end = now + seconds;
        while (now < end)
            tick(1 / hz);
    }
    template <class F> bool runUntil(F done, double limit = 600)
    {
        const double end = now + limit;
        while (now < end)
        {
            tick(1 / hz);
            if (done(*this))
                return true;
        }
        return false;
    }
    const State& s() const { return day.state; }
    Vec at() const { return place(day.state, now); }
    // A horse takes a prop in its mouth at some place.
    void grab(int p, Vec where)
    {
        seen.props[p].held = true, seen.props[p].at = where + Vec{0, 0, extent(p).z};
    }
    void drop(int p, Vec where)
    {
        seen.props[p].held = false, seen.props[p].at = where + Vec{0, 0, extent(p).z};
    }
    void snatch(int p, Vec where) // a field reset takes it from his hands
    {
        seen.props[p].at = where + Vec{0, 0, extent(p).z}, seen.props[p].lost = true, seen.props[p].held = false;
        if (carried == p)
            carried = kNothing;
    }
    int count(Order::What w, int prop) const
    {
        int n = 0;
        for (const Order& o : orders)
            n += o.what == w && o.prop == prop;
        return n;
    }
    bool inCrate(int p) const { return length(seen.props[p].at - crated(p)) <= 1; }
    bool atHome(int p) const { return distance(seen.props[p].at, home(p)) <= 1; }
    double started(Chore c, size_t nth = 0) const
    {
        for (const auto& k : chores)
            if (k.second == c && nth-- == 0)
                return k.first;
        return -1;
    }
    // Runs to the first moment the chore is in state `act`.
    bool until(Chore c, Act a, double limit = 600)
    {
        return runUntil([&](Yard& y) { return y.s().chore == c && y.s().act == a; }, limit);
    }
    void print() const
    {
        for (const State& k : trail)
            std::printf("  %8.2f %-6s %-7s (%.0f,%.0f)->(%.0f,%.0f) gaze(%.0f,%.0f) tgt %d carry %d\n", k.since - 1000, kChoreNames[int(k.chore)],
                        kActNames[int(k.act)], k.from.x, k.from.y, k.to.x, k.to.y, k.gaze.x, k.gaze.y, k.target == kNothing ? -1 : k.target,
                        k.carrying == kNothing ? -1 : k.carrying);
    }
};


// ---------------------------------------------------------------------------------------------
// Checks on the list of acts that started.

// Every act begins where the last one ended. Returns what broke, or null.
const char* chainBreak(const std::vector<State>& t)
{
    for (size_t i = 0; i < t.size(); ++i)
    {
        const State& n = t[i];
        const bool moving = n.act == Act::Walk || n.act == Act::Rise || n.act == Act::LieDown;
        if (!moving && distance(n.from, n.to) > 1e-9)
            return "a standing act moves";
        if (n.act == Act::Rise && (distance(n.from, kCot) > 1e-6 || distance(n.to, kDoorstep.at) > 1e-6 || deg(n.yaw, 180) > 1e-9))
            return "Rise is not cot to doorstep";
        if (n.act == Act::LieDown && (distance(n.to, kCot) > 1e-6 || deg(n.yaw, kLyingYaw) > 1e-9))
            return "LieDown does not end on the cot";
        if (n.act == Act::Rest && distance(n.to, kCot) > 1e-6)
            return "Rest is not on the cot";
        if (!i)
            continue;
        const State& o = t[i - 1];
        if (n.since < o.since - 1e-9)
            return "time went back";
        if (distance(n.from, place(o, n.since)) > 1e-6)
            return "place jumps";
        if (deg(n.yawFrom, facing(o, n.since)) > 1e-6)
            return "facing jumps";
        if (std::fabs(n.strode - strode(o, n.since)) > 1e-6)
            return "strode jumps";
    }
    return nullptr;
}

// Every walk starts after a Look or Wait that faces it or after another leg. A Look gazes at the trip's destination.
const char* lookBeforeWalk(const std::vector<State>& t)
{
    for (size_t i = 0; i < t.size(); ++i)
    {
        const State& w = t[i];
        if (w.act != Act::Walk)
            continue;
        if (!i)
            return "a walk with nothing before it";
        const State& p = t[i - 1];
        if (p.act != Act::Look && p.act != Act::Wait && p.act != Act::Walk)
            return "a walk without a Look or Wait";
        if (p.act != Act::Walk && deg(p.yaw, heading(w.from, w.to)) > 1)
            return "the Look or Wait does not face the walk";
        if (p.act == Act::Look && distance(p.gaze, w.gaze) > 1e-6)
            return "the Look gazes somewhere else than the walk";
    }
    return nullptr;
}

// Reading only gaze: every leg of a trip gazes at one point and he arrives within an arm of it.
const char* gazeTellsDestination(const std::vector<State>& t)
{
    for (size_t i = 0; i < t.size(); ++i)
    {
        if (t[i].act != Act::Walk)
            continue;
        size_t j = i;
        while (j + 1 < t.size() && t[j + 1].act == Act::Walk)
            ++j;
        for (size_t k = i; k <= j; ++k)
            if (distance(t[k].gaze, t[i].gaze) > 1e-6)
                return "the gaze changes during a trip";
        if (distance(t[i].gaze, t[j].to) > 130) // he puts things down a step away from the spot and takes within an arm
            return "the gaze is not where the trip ends";
        i = j;
    }
    return nullptr;
}

int count(const std::vector<State>& t, Act a)
{
    int n = 0;
    for (const State& s : t)
        n += s.act == a;
    return n;
}

Block horseAt(Vec at, double yaw = 0, double hx = 110, double hy = 45) { return {at, yaw, hx, hy}; }
// A point `d` cm ahead of him along the leg he is walking.
Vec ahead(const Yard& y, double d)
{
    const State& s = y.s();
    const double r = heading(s.from, s.to) * 3.14159265358979 / 180;
    return y.at() + Vec{std::cos(r), std::sin(r), 0} * d;
}

// ---------------------------------------------------------------------------------------------
// An undisturbed day.

TEST(anUndisturbedDayVisitsEveryChoreInOrder)
{
    Yard y;
    CHECK(y.runUntil([](Yard& k) { return k.s().day == 2; }, 900));
    const Chore order[] = {Chore::Sleep, Chore::Wake, Chore::Feed, Chore::Apples, Chore::Haul,
                           Chore::Fence, Chore::Lunch, Chore::Tidy, Chore::Sleep, Chore::Wake};
    CHECK(y.chores.size() == std::size(order));
    for (size_t i = 0; i < y.chores.size() && i < std::size(order); ++i)
        CHECK(y.chores[i].second == order[i]);
    CHECK(y.bad == 0);
    if (y.bad)
        std::printf("    %s\n", y.why);
    CHECK(count(y.trail, Act::GiveUp) == 0);
    CHECK(count(y.trail, Act::Wait) == 0);
    CHECK(count(y.trail, Act::Pour) == 1 && count(y.trail, Act::Hammer) == 1 && count(y.trail, Act::Eat) == 1);
    CHECK(count(y.trail, Act::Rise) == 2 || count(y.trail, Act::Rise) == 1);
    // Five props taken and put back, three apples sent home at night.
    for (int p = 0; p < kProps; ++p)
        CHECK(y.count(Order::Take, p) == (p == Toolbox ? 2 : 1) && y.count(Order::Put, p) == (p == Bucket ? 1 : 2));
    // A day, Wake to Wake, takes about 134 s.
    const double day = y.chores.back().first - y.started(Chore::Wake);
    CHECK(day > 120 && day < 150);
    // What the day left behind.
    CHECK(y.atHome(Bucket) && y.atHome(Toolbox));
    for (int a = Apple1; a <= Apple3; ++a)
        CHECK(y.atHome(a));
    CHECK(!y.s().fed && !y.s().mended);
    CHECK(chainBreak(y.trail) == nullptr);
    CHECK(lookBeforeWalk(y.trail) == nullptr);
    CHECK(gazeTellsDestination(y.trail) == nullptr);
}

TEST(theDayLeavesTheYardMended)
{
    Yard y;
    bool fed = false, mended = false, crated = false;
    y.runUntil(
        [&](Yard& k) {
            const State& s = k.s();
            fed |= s.chore == Chore::Feed && s.fed;
            if (s.chore == Chore::Haul && s.act == Act::Look && k.s().carrying == kNothing)
                crated = k.inCrate(Apple1) && k.inCrate(Apple2) && k.inCrate(Apple3);
            mended |= s.chore == Chore::Lunch && s.mended;
            return s.chore == Chore::Sleep && s.act == Act::Rest && s.day == 1;
        },
        900);
    CHECK(fed && mended && crated);
    CHECK(y.s().fed && y.s().mended);
    // The state only ever changes as an act starts.
    for (size_t i = 1; i < y.trail.size(); ++i)
        if (y.trail[i].chore == y.trail[i - 1].chore && y.trail[i].act != Act::Pour)
            CHECK(y.trail[i].fed == y.trail[i - 1].fed || y.trail[i - 1].act == Act::Pour);
}

TEST(threeDaysInARowAreTheSame)
{
    for (const double hz : {20., 60., 120.})
    {
        Yard y;
        y.hz = hz;
        CHECK(y.runUntil([](Yard& k) { return k.s().day == 4; }, 900));
        // Offsets of every chore from its day's Wake.
        std::vector<std::vector<double>> days;
        for (size_t i = 0; i < y.chores.size(); ++i)
            if (y.chores[i].second == Chore::Wake)
                days.push_back({});
        size_t d = size_t(-1);
        for (const auto& c : y.chores)
        {
            if (c.second == Chore::Wake)
                ++d;
            if (d != size_t(-1) && d < days.size())
                days[d].push_back(c.first - y.chores[0].first - 12 - (d ? 0 : 0));
        }
        CHECK(days.size() >= 3);
        for (size_t k = 1; k + 1 < days.size(); ++k)
        {
            CHECK(days[k].size() == 8);
            for (size_t i = 0; i < days[k].size() && i < days[1].size(); ++i)
                CHECK_NEAR(days[k][i] - days[k][0], days[1][i] - days[1][0], 1e-6);
        }
        CHECK(y.bad == 0);
    }
}

// ---------------------------------------------------------------------------------------------
// Properties of the act chain.

// What the horses might do, at random.
struct Chaos
{
    ht::Gen& g;
    std::array<Vec, 8> vel{};
    double rate;
    explicit Chaos(ht::Gen& gen, double r) : g(gen), rate(r) {}
    Vec inYardPoint() { return kYard + Vec{g.range(-700, 700), g.range(-600, 600), 0}; }
    void step(Yard& y, double dt)
    {
        Seen& s = y.seen;
        for (size_t i = 0; i < s.bodies.size(); ++i)
        {
            Block& b = s.bodies[i];
            if (g.chance(.5 * dt))
                vel[i] = Vec{g.range(-1, 1), g.range(-1, 1), 0} * (g.chance(.4) ? 0 : g.range(50, 250));
            b.at = b.at + vel[i] * dt;
            if (distance(b.at, kYard) > 1100)
                vel[i] = (kYard - b.at) * (1 / 6.), b.at = b.at + vel[i] * dt;
            b.yaw += g.range(-30, 30) * dt;
        }
        for (int p = 0; p < kProps; ++p)
            if (s.props[p].held)
            {
                s.props[p].at = s.props[p].at + Vec{g.range(-1, 1), g.range(-1, 1), 0} * (200 * dt);
                if (g.chance(.3 * dt))
                    s.props[p].held = false;
            }
        if (!g.chance(rate * dt))
            return;
        const int p = g.between(0, kProps - 1);
        const Vec where = g.chance(.85) ? inYardPoint() : kYard + Vec{1200, 0, 0};
        switch (g.between(0, 5))
        {
        case 0:
        case 1:
            if (y.carried != p)
                y.grab(p, g.chance(.5) ? s.props[p].at : where);
            break;
        case 2:
            if (y.carried != p)
                y.drop(p, s.props[p].at);
            break;
        case 3:
            if (y.carried == p)
                y.snatch(p, where);
            else if (!s.props[p].held)
                y.drop(p, where);
            break;
        case 4:
            if (s.bodies.size() < 5)
            {
                s.bodies.push_back(horseAt(g.chance(.5) ? y.at() + Vec{g.range(-200, 200), g.range(-200, 200), 0} : inYardPoint(), g.range(0, 360),
                                           g.range(50, 130), g.range(30, 60)));
            }
            break;
        default:
            if (!s.bodies.empty())
                s.bodies.erase(s.bodies.begin() + g.between(0, int(s.bodies.size()) - 1));
        }
    }
};

// The day with horses, at a random tick rate with the odd hitch. Returns the yard so the properties can read it.
void runChaos(Yard& y, ht::Gen& g, double rate, int days, bool hitches)
{
    Chaos c(g, rate);
    y.hz = g.range(20, 120);
    const int target = y.s().day + days;
    for (double limit = y.now + 5000; y.now < limit && y.s().day < target;)
    {
        const double dt = hitches && g.chance(.004) ? .5 : 1 / y.hz;
        c.step(y, dt);
        y.tick(dt);
    }
}

PROPERTY(actsBeginWhereTheLastEnded, 30)
{
    Yard y;
    runChaos(y, g, g.chance(.5) ? 0 : .3, 1, true);
    ht::note("hz %.1f", y.hz);
    CHECK(y.s().day >= 1);
    const char* b = chainBreak(y.trail);
    if (b)
        ht::note("%s", b);
    CHECK(!b);
    CHECK(y.bad == 0);
    if (y.bad)
        ht::note("%s", y.why);
}

TEST(walkingLegsJoinAtTheScheduledEnd)
{
    Yard y;
    y.hz = 37;
    y.runUntil([](Yard& k) { return k.s().day == 1 && k.s().chore == Chore::Sleep; });
    int joins = 0;
    for (size_t i = 1; i < y.trail.size(); ++i)
        if (y.trail[i].act == Act::Walk && y.trail[i - 1].act == Act::Walk)
        {
            ++joins;
            CHECK_NEAR(y.trail[i].since, y.trail[i - 1].since + duration(y.trail[i - 1]), 1e-9);
        }
    CHECK(joins >= 2);
}

TEST(aLongHitchNeverReplaysABacklog)
{
    Yard y;
    y.until(Chore::Apples, Act::Walk);
    const size_t before = y.trail.size();
    const double was = y.now;
    y.tick(20); // twenty seconds with no ticks at all
    CHECK(y.bad == 0);
    CHECK(y.trail.size() > before);
    for (size_t i = before; i < y.trail.size(); ++i)
        CHECK(y.trail[i].since >= y.now - .25 - 1e-9);
    CHECK(y.now - was == 20);
    CHECK(chainBreak(y.trail) == nullptr);
}

TEST(heNeverWalksThroughBlocks)
{
    Yard y;
    y.hz = 20;
    y.runUntil([](Yard& k) { return k.s().day == 2; }, 900);
    int legs = 0;
    for (const State& s : y.trail)
        if (s.act == Act::Walk)
        {
            ++legs;
            for (const Block& b : blocks())
                CHECK(!path::crosses(b, 0, s.from, s.to));
        }
    CHECK(legs > 10);
    CHECK(y.bad == 0);
}

TEST(everyWalkFollowsALookAndTheGazeTellsWhereItGoes)
{
    Yard y;
    y.runUntil([](Yard& k) { return k.s().day == 2; }, 900);
    CHECK(lookBeforeWalk(y.trail) == nullptr);
    CHECK(gazeTellsDestination(y.trail) == nullptr);
    // Each trip begins with a Look that gazes at the thing he fetches or at where he puts it.
    for (size_t i = 1; i < y.trail.size(); ++i)
        if (y.trail[i].act == Act::Walk && y.trail[i - 1].act == Act::Look && y.trail[i].target != kNothing)
            CHECK(y.trail[i - 1].target == y.trail[i].target);
}

// ---------------------------------------------------------------------------------------------
// Rejected actions.

TEST(anAppleHeldAllDayGetsNoOrderAndTheDayFinishes)
{
    Yard y;
    y.grab(Apple1, home(Apple1));
    CHECK(y.runUntil([](Yard& k) { return k.s().day == 3; }, 900));
    CHECK(y.count(Order::Take, Apple1) == 0 && y.count(Order::Put, Apple1) == 0);
    CHECK(y.count(Order::Take, Apple2) == 2 && y.count(Order::Take, Apple3) == 2);
    CHECK(y.bad == 0);
    // He stared at it for no longer than his patience, once a day.
    double waited = 0;
    for (const State& s : y.trail)
        if (s.act == Act::Wait)
        {
            CHECK(s.target == Apple1);
            waited += duration(s);
        }
    CHECK_NEAR(waited, 2 * kPatience, 1e-9);
    CHECK(count(y.trail, Act::GiveUp) == 2);
    for (size_t i = 0; i + 1 < y.chores.size(); ++i)
        CHECK(y.chores[i + 1].first - y.chores[i].first < kChoreBound);
}

TEST(neverTakesOutOfAMouthEvenOnArrival)
{
    Yard y;
    // A horse grabs the apple just as he arrives.
    y.hook = [](Yard& k) {
        if (k.s().chore == Chore::Apples && k.s().act == Act::Walk && k.s().carrying == kNothing && !k.seen.props[k.s().target].held &&
            distance(k.at(), k.s().to) < 20)
            k.grab(k.s().target, k.seen.props[k.s().target].at);
    };
    y.runUntil([](Yard& k) { return k.s().chore == Chore::Haul; }, 300);
    CHECK(y.bad == 0);
    CHECK(count(y.trail, Act::Wait) >= 1);
}

TEST(aMovedAppleSendsHimBackToLookAndWalk)
{
    Yard y;
    y.until(Chore::Apples, Act::Walk);
    const int a = y.s().target;
    const size_t at = y.trail.size();
    y.run(.5);
    y.drop(a, y.seen.props[a].at + Vec{-250, 90, 0} - Vec{0, 0, extent(a).z});
    y.tick(1 / y.hz);
    CHECK(y.s().act == Act::Look);
    CHECK(distance(y.s().gaze, y.seen.props[a].at) < 1);
    CHECK(y.trail.size() > at);
    y.runUntil([](Yard& k) { return k.s().chore == Chore::Haul; }, 300);
    CHECK(y.inCrate(a) && y.bad == 0 && y.count(Order::Take, a) == 1);
    CHECK(lookBeforeWalk(y.trail) == nullptr);
}

TEST(anAppleThatKeepsMovingIsGivenUpOnAfterFourTries)
{
    Yard y;
    y.until(Chore::Apples, Act::Walk);
    const int a = y.s().target;
    int moves = 0;
    y.hook = [&](Yard& k) {
        if (k.s().chore == Chore::Apples && k.s().act == Act::Walk && k.s().target == a && k.s().carrying == kNothing)
        {
            ++moves;
            const Vec p = k.seen.props[a].at;
            k.drop(a, Vec{p.x + (moves % 2 ? -150 : 150), p.y + 100, 0});
        }
    };
    CHECK(y.runUntil([](Yard& k) { return k.s().chore == Chore::Haul; }, 300));
    CHECK(moves == kMaxMoves + 1);
    CHECK(y.count(Order::Take, a) == 0 && y.count(Order::Put, a) == 0);
    CHECK(count(y.trail, Act::GiveUp) == 1 && y.bad == 0);
    // The other two apples are in the crate.
    int in = 0;
    for (int i = Apple1; i <= Apple3; ++i)
        in += y.inCrate(i);
    CHECK(in == 2);
}

TEST(anAppleThrownOutOfTheYardIsLookedAtThenGivenUp)
{
    Yard y;
    y.until(Chore::Apples, Act::Walk);
    const int a = y.s().target;
    y.run(.4);
    y.drop(a, kYard + Vec{kYardRadius + 400, 0, 0});
    y.tick(1 / y.hz);
    CHECK(y.s().act == Act::Look && distance(y.s().gaze, y.seen.props[a].at) < 1 && y.s().target == a);
    y.until(Chore::Apples, Act::GiveUp, 5);
    CHECK(y.s().act == Act::GiveUp);
    // The look lasts its full length and the give-up follows it.
    CHECK(y.trail[y.trail.size() - 2].act == Act::Look);
    y.runUntil([](Yard& k) { return k.s().chore == Chore::Haul; }, 300);
    CHECK(y.count(Order::Take, a) == 0 && y.bad == 0);
    CHECK(y.started(Chore::Haul) - y.started(Chore::Apples) < 80);
}

TEST(aBucketOutsideTheYardSkipsFeedingButNotTheDay)
{
    Yard y;
    y.seen.props[Bucket].at = kYard + Vec{kYardRadius + 300, 0, 40};
    y.runUntil([](Yard& k) { return k.s().day == 2; }, 900);
    CHECK(y.count(Order::Take, Bucket) == 0 && count(y.trail, Act::Pour) == 0);
    CHECK(y.count(Order::Take, Toolbox) == 2 && y.bad == 0);
    CHECK(y.started(Chore::Apples) > 0);
}

TEST(anAppleDroppedAgainWhileHeWaitsIsStillFetched)
{
    Yard y;
    y.grab(Apple3, home(Apple3));
    double dropped = -1;
    int grabs = 0;
    y.hook = [&](Yard& k) {
        if (k.s().chore != Chore::Apples)
            return;
        if (k.s().act == Act::Wait && k.s().target == Apple3 && dropped < 0 && k.now - k.s().since > 1.5)
            dropped = k.now, k.drop(Apple3, home(Apple3) + Vec{-150, 120, 0});
        // He sets off for it and the horse takes it again once.
        if (dropped > 0 && grabs == 0 && k.s().act == Act::Walk && k.s().target == Apple3 && k.now - dropped > 1.0)
            ++grabs, k.grab(Apple3, k.seen.props[Apple3].at - Vec{0, 0, extent(Apple3).z});
        if (grabs == 1 && grabs < 2 && k.s().act == Act::Wait && k.now - dropped > 3.0)
            ++grabs, k.drop(Apple3, home(Apple3) + Vec{-60, 200, 0});
    };
    y.runUntil([](Yard& k) { return k.s().chore == Chore::Haul; }, 300);
    CHECK(grabs == 2);
    CHECK(y.inCrate(Apple3) && y.count(Order::Take, Apple3) == 1 && y.bad == 0);
    // All his waiting for that apple stayed within his patience.
    double waited = 0;
    for (size_t i = 0; i + 1 < y.trail.size(); ++i)
        if (y.trail[i].act == Act::Wait && y.trail[i].target == Apple3)
            waited += y.trail[i + 1].since - y.trail[i].since;
    CHECK(waited <= kPatience + 1e-6);
}

TEST(aHorseThatHoldsOnAcrossDropsExhaustsHisPatienceOnce)
{
    Yard y;
    y.grab(Apple3, home(Apple3));
    // The horse lets go for a moment every second and takes it again at once.
    y.hook = [](Yard& k) {
        if (k.s().chore == Chore::Apples)
            k.seen.props[Apple3].held = std::fmod(k.now, 1.0) > .05;
    };
    y.runUntil([](Yard& k) { return k.s().chore == Chore::Haul; }, 300);
    CHECK(y.bad == 0);
    CHECK(y.started(Chore::Haul) - y.started(Chore::Apples) < kChoreBound);
}

TEST(aPropTakenFromHisHandsIsNoLongerHisAndHeFetchesItAgain)
{
    Yard y;
    y.runUntil([](Yard& k) { return k.s().chore == Chore::Haul && k.s().act == Act::Walk && k.s().carrying == Toolbox; });
    y.run(2);
    const size_t puts = y.count(Order::Put, Toolbox);
    y.snatch(Toolbox, Vec{1700, -250, 0});
    y.tick(1 / y.hz);
    CHECK(y.s().carrying == kNothing && y.carried == kNothing);
    CHECK(y.s().act == Act::Look && y.s().target == Toolbox && distance(y.s().gaze, Vec{1700, -250, 0}) < 1);
    CHECK(y.count(Order::Put, Toolbox) == puts);
    y.runUntil([](Yard& k) { return k.s().chore == Chore::Fence; }, 300);
    CHECK(y.count(Order::Take, Toolbox) == 2 && y.count(Order::Put, Toolbox) == 1);
    CHECK(distance(y.seen.props[Toolbox].at, kToolsAtFence) < 1 && y.bad == 0);
}

TEST(aBucketSnatchedWhilePouringIsFetchedAndTheDayGoesOn)
{
    Yard y;
    y.until(Chore::Feed, Act::Pour);
    y.run(1);
    y.snatch(Bucket, Vec{2100, -600, 0});
    y.tick(1 / y.hz);
    CHECK(y.s().carrying == kNothing && y.s().act == Act::Look && y.s().target == Bucket);
    y.runUntil([](Yard& k) { return k.s().day == 2; }, 900);
    CHECK(y.bad == 0 && y.atHome(Bucket) && y.count(Order::Take, Bucket) == 2);
}

TEST(aPropSnatchedWhilePuttingDownGetsNoPutOrder)
{
    Yard y;
    y.until(Chore::Haul, Act::Put);
    const size_t puts = y.count(Order::Put, Toolbox);
    y.run(.4);
    y.snatch(Toolbox, Vec{2000, 0, 0});
    y.tick(1 / y.hz);
    CHECK(y.count(Order::Put, Toolbox) == puts);
    CHECK(y.s().carrying == kNothing && y.s().target == Toolbox);
    y.runUntil([](Yard& k) { return k.s().chore == Chore::Fence; }, 300);
    CHECK(y.count(Order::Put, Toolbox) == puts + 1 && y.bad == 0);
}

// ---------------------------------------------------------------------------------------------
// Bodies.

TEST(aBodyInTheWayMakesHimWaitAndHeGoesOnWhenItLeaves)
{
    Yard y;
    y.runUntil([](Yard& k) { return k.s().chore == Chore::Feed && k.s().act == Act::Walk && k.s().carrying == Bucket; });
    y.run(1);
    const Vec gaze = y.s().gaze;
    y.seen.bodies = {horseAt(ahead(y, 120), heading(y.s().from, y.s().to))};
    y.tick(1 / y.hz);
    CHECK(y.s().act == Act::Wait && y.s().target == kNothing && y.s().carrying == Bucket);
    CHECK(distance(y.s().gaze, y.seen.bodies[0].at) < 1);
    const double waitFrom = y.s().since;
    y.run(2);
    y.seen.bodies.clear();
    const double gone = y.now;
    CHECK(y.runUntil([](Yard& k) { return k.s().act != Act::Wait; }, 5));
    CHECK(y.s().act == Act::Walk && distance(y.s().gaze, gaze) < 1e-6);
    CHECK(y.s().since - gone < kClearFor + 2. / y.hz);
    CHECK(y.s().since - waitFrom < 2.6);
    y.runUntil([](Yard& k) { return k.s().act == Act::Pour; }, 100);
    CHECK(count(y.trail, Act::GiveUp) == 0 && y.bad == 0);
    CHECK(lookBeforeWalk(y.trail) == nullptr);
}

TEST(aBodyThatStaysMakesHimWaitHisPatienceThenGoRound)
{
    Yard y;
    y.runUntil([](Yard& k) { return k.s().chore == Chore::Feed && k.s().act == Act::Walk && k.s().carrying == Bucket; });
    y.run(1);
    const Block horse = horseAt(ahead(y, 120), heading(y.s().from, y.s().to) + 90, 150, 60);
    y.seen.bodies = {horse};
    y.tick(1 / y.hz);
    CHECK(y.s().act == Act::Wait);
    const double since = y.s().since;
    CHECK(y.runUntil([](Yard& k) { return k.s().act != Act::Wait; }, 10));
    CHECK_NEAR(y.s().since - since, kPatience, 1e-9);
    CHECK(y.s().act == Act::Look); // the detour is announced like any trip
    y.runUntil([](Yard& k) { return k.s().act == Act::Pour; }, 100);
    CHECK(y.s().act == Act::Pour && y.bad == 0 && count(y.trail, Act::GiveUp) == 0);
    for (size_t i = 0; i < y.trail.size(); ++i)
        if (y.trail[i].since > since && y.trail[i].act == Act::Walk)
            CHECK(!path::crosses(horse, 0, y.trail[i].from, y.trail[i].to));
    CHECK(lookBeforeWalk(y.trail) == nullptr);
}

TEST(aBodyThatKeepsBlockingMakesHimPutDownWhatHeCarriesAndMoveOn)
{
    Yard y;
    bool chase = true;
    y.hook = [&](Yard& k) {
        if (chase && k.s().chore == Chore::Feed && k.s().carrying == Bucket)
        {
            if (k.s().act == Act::Walk)
                k.seen.bodies = {horseAt(ahead(k, 110), heading(k.s().from, k.s().to))};
        }
        else if (k.s().chore != Chore::Feed)
            k.seen.bodies.clear();
    };
    CHECK(y.runUntil([](Yard& k) { return k.s().chore == Chore::Apples; }, 300));
    chase = false;
    CHECK(y.bad == 0);
    CHECK(y.started(Chore::Apples) - y.started(Chore::Feed) < 80);
    CHECK(y.s().carrying == kNothing && y.carried == kNothing);
    // He set it down by his feet, then shrugged.
    size_t k = y.trail.size();
    while (k-- > 0 && y.trail[k].chore != Chore::Feed)
        ;
    CHECK(y.trail[k].act == Act::GiveUp && y.trail[k].carrying == kNothing);
    CHECK(y.trail[k - 1].act == Act::Put && y.trail[k - 1].carrying == Bucket);
    const Order& o = y.orders.back();
    CHECK(o.what == Order::Put && o.prop == Bucket && !o.still);
    CHECK(distance(o.at, y.trail[k].from) < 60 && std::fabs(o.at.z - extent(Bucket).z) < 1e-9);
    CHECK(distance(y.trail[k - 1].gaze, o.at) < 1);
    CHECK(count(y.trail, Act::Pour) == 0);
    // Tidy brings it home.
    y.runUntil([](Yard& q) { return q.s().chore == Chore::Sleep; }, 600);
    y.run(1);
    CHECK(y.atHome(Bucket));
}

TEST(aBodyOnTheDestinationMakesHimGiveTheChoreUp)
{
    Yard y;
    y.until(Chore::Lunch, Act::Look);
    y.seen.bodies = {horseAt(kAtStump.at, 0, 100, 50)};
    const double begun = y.now;
    CHECK(y.runUntil([](Yard& k) { return k.s().chore == Chore::Tidy; }, 200));
    CHECK(y.now - begun < 40);
    CHECK(count(y.trail, Act::Eat) == 0 && count(y.trail, Act::GiveUp) == 1 && y.bad == 0);
    for (size_t i = 0; i < y.trail.size(); ++i)
        if (y.trail[i].act == Act::Walk)
            CHECK(distance(y.trail[i].to, kAtStump.at) > 0 || y.trail[i].chore == Chore::Lunch);
}

TEST(ifHeCannotReachTheDoorstepHeSkipsTheRestButTheNightHappensOnce)
{
    Yard y;
    y.until(Chore::Sleep, Act::Look);
    y.seen.bodies = {horseAt(kDoorstep.at, 0, 100, 60)};
    CHECK(y.runUntil([](Yard& k) { return k.s().chore == Chore::Wake; }, 300));
    CHECK(y.s().day == 2 && !y.s().fed && !y.s().mended);
    CHECK(count(y.trail, Act::LieDown) == 0 && count(y.trail, Act::Rise) == 1); // only the first morning's
    for (int a = Apple1; a <= Apple3; ++a)
        CHECK(y.count(Order::Put, a) == 2 && y.atHome(a));
    CHECK(y.s().act == Act::Look && y.bad == 0);
    // Once the way is free the next night happens as usual, once.
    y.seen.bodies.clear();
    CHECK(y.runUntil([](Yard& k) { return k.s().chore == Chore::Wake && k.s().day == 3; }, 600));
    for (int a = Apple1; a <= Apple3; ++a)
        CHECK(y.count(Order::Put, a) == 4 && y.atHome(a));
    CHECK(count(y.trail, Act::Rise) == 2);
    CHECK(chainBreak(y.trail) == nullptr);
}

TEST(ahorseCannotStallAnyChoreForLongerThanTheBound)
{
    // Each chore against one stubborn horse standing where it hurts most.
    const Vec spots[] = {home(Bucket), kAtTrough.at, home(Apple3), kAtCrate.at, kToolsAtFence, kAtFence.at, kAtStump.at, kDoorstep.at};
    for (const Vec spot : spots)
    {
        Yard y;
        y.seen.bodies = {horseAt(spot, 30, 90, 50)};
        y.grab(Apple2, home(Apple2));
        CHECK(y.runUntil([](Yard& k) { return k.s().day == 2; }, 3000));
        for (size_t i = 0; i + 1 < y.chores.size(); ++i)
            CHECK(y.chores[i + 1].first - y.chores[i].first <= kChoreBound);
        CHECK(y.bad == 0);
    }
}

TEST(beginJumpsToAChore)
{
    for (int c = 0; c < kChores; ++c)
    {
        Yard y{Chore(c)};
        const Chore want = Chore(c) == Chore::Fence ? Chore::Haul : Chore(c);
        CHECK(y.s().chore == want);
        const Act first = want == Chore::Sleep ? Act::Rest : want == Chore::Wake ? Act::Rise : Act::Look;
        CHECK(y.s().act == first);
        if (first == Act::Look)
            CHECK(distance(y.at(), kDoorstep.at) < 1e-9);
        y.run(1 / y.hz);
        const bool feeds = c == int(Chore::Wake) || c == int(Chore::Feed);
        CHECK(feeds || y.runUntil([](Yard& k) { return k.s().day >= 1 && k.s().chore == Chore::Feed; }, 900));
        CHECK(y.bad == 0);
        CHECK(chainBreak(y.trail) == nullptr);
    }
    Yard f(Chore::Fence);
    f.run(.5);
    f.runUntil([](Yard& k) { return k.s().chore == Chore::Fence && k.s().act == Act::Hammer; }, 200);
    CHECK(f.s().act == Act::Hammer && f.s().mended == false);
    f.run(7.1);
    CHECK(f.s().mended);
    Yard t(Chore::Tidy);
    t.seen.props[Toolbox].at = kToolsAtFence + Vec{0, 0, 14};
    t.run(3);
    CHECK(t.s().chore == Chore::Tidy && t.s().target == Toolbox && t.trail[0].act == Act::Look);
}

// ---------------------------------------------------------------------------------------------
// Everything at once.

PROPERTY(horsesAndResetsNeverBreakTheDay, 24)
{
    Yard y;
    runChaos(y, g, g.range(.05, .6), 2, true);
    ht::note("hz %.1f day %d", y.hz, y.s().day);
    CHECK(y.s().day >= 2);
    CHECK(y.bad == 0);
    if (y.bad)
        ht::note("%s at %.1f", y.why, y.now - 1000);
    for (size_t i = 0; i + 1 < y.chores.size(); ++i)
    {
        const double d = y.chores[i + 1].first - y.chores[i].first;
        if (d > kChoreBound)
            ht::note("%s lasted %.0f s", kChoreNames[int(y.chores[i].second)], d);
        CHECK(d <= kChoreBound);
    }
    const char* b = chainBreak(y.trail);
    const char* l = lookBeforeWalk(y.trail);
    if (b)
        ht::note("%s", b);
    if (l)
        ht::note("%s", l);
    CHECK(!b && !l);
    for (const State& s : y.trail)
        CHECK(std::isfinite(s.since) && std::isfinite(s.yaw) && std::isfinite(s.strode));
}

PROPERTY(aStubbornHorseNeverSticksTheDay, 12)
{
    Yard y;
    // One horse that parks wherever he is heading, or on a spot, and grabs props.
    const Vec spot = g.pick(std::vector<Vec>{home(Bucket), kAtTrough.at, kAtCrate.at, kToolsAtFence, kAtFence.at, kAtStump.at, kDoorstep.at, kCot});
    const bool chaser = g.chance(.5);
    y.seen.bodies = {horseAt(spot, g.range(0, 180), g.range(60, 130), g.range(30, 60))};
    if (g.chance(.5))
        y.grab(g.between(0, kProps - 1), kYard);
    y.hook = [&](Yard& k) {
        if (chaser && k.s().act == Act::Walk)
            k.seen.bodies[0].at = ahead(k, 110);
    };
    y.hz = g.range(20, 120);
    CHECK(y.runUntil([](Yard& k) { return k.s().day == 2; }, 4000));
    CHECK(y.bad == 0);
    for (size_t i = 0; i + 1 < y.chores.size(); ++i)
    {
        if (y.chores[i + 1].first - y.chores[i].first > kChoreBound)
            ht::note("%s lasted %.0f s", kChoreNames[int(y.chores[i].second)], y.chores[i + 1].first - y.chores[i].first);
        CHECK(y.chores[i + 1].first - y.chores[i].first <= kChoreBound);
    }
}
} // namespace

HORSETEST_MAIN()
