#pragma once
// George: what he does next. The server steps one Day; Tools/George/routine.test.cpp drives the same
// code. Plain C++20 with no Unreal types.
//
// The day is a list of jobs per chore. A job is one trip (Look, then straight Walk legs along a route
// round the solid things) and one closing act. Everything the horses can do to it is handled where it
// happens: a prop in a mouth, a prop moved, a body in the way, a prop taken out of his hands.
//
// Time bounds. A job in motion lasts at most kJobBudget, a chore at most kChoreBudget in motion, then
// he puts down what he holds, gives up and moves on. Acts that do not depend on a horse add at most
// kChoreBound - kChoreBudget. So the chore always changes within kChoreBound seconds.
#include "Features/George/Farm.h"
#include <limits>

namespace george
{
// What the server sees each tick.
struct Seen
{
    struct Thing
    {
        Vec at;            // its middle. z is above the ground under it
        bool held = false; // in a horse's mouth
        bool lost = false; // a field reset just took it out of George's hands
    };
    std::array<Thing, kProps> props;
    std::vector<Block> bodies; // horses, bales, cart and plank: solid things that can move
};

// What the server must do to a prop now.
struct Order
{
    enum What : uint8_t
    {
        Take, // into his hands
        Put,  // out of his hands, or out of the crate overnight, to `at`
    };
    What what = Take;
    int prop = 0;
    Vec at;             // the prop's middle. z is above the ground
    bool still = false; // stays exactly there until a horse touches it
};

inline constexpr double kLookAhead = 130, kHalfWidth = 45; // the corridor he checks while he walks
inline constexpr double kClearFor = .5;                    // it must be empty this long before he walks on
inline constexpr double kJobBudget = 120;                  // seconds one job may stay in motion
inline constexpr double kChoreBudget = 400;                // seconds one chore may stay in motion
inline constexpr double kChoreBound = 450;                 // the chore has changed by then, whatever the horses do
inline constexpr int kMaxMoves = 4, kMaxDetours = 2;
inline constexpr double kNear = 250;                       // he stops for a prop in a mouth this close
inline constexpr double kSlack = 40;                       // how far a prop may be from where he expects it

// Routes and rectangles. Plain geometry with no state, public so the tests can ask the same questions.
namespace path
{
inline constexpr double kPi = 3.14159265358979;
inline constexpr double kGap = kGirth + 5; // the planner keeps this far from a block
inline constexpr double kCore = 10;        // the start or goal inside the gap may come this close
inline constexpr double kEdge = .05;       // a path along a block's edge is not through it

inline Vec ground(Vec p) { return {p.x, p.y, 0}; }
inline Vec toLocal(const Block& b, Vec p)
{
    const double r = b.yaw * kPi / 180, c = std::cos(r), s = std::sin(r), dx = p.x - b.at.x, dy = p.y - b.at.y;
    return {dx * c + dy * s, dy * c - dx * s, 0};
}
inline Vec toWorld(const Block& b, double x, double y)
{
    const double r = b.yaw * kPi / 180, c = std::cos(r), s = std::sin(r);
    return {b.at.x + x * c - y * s, b.at.y + x * s + y * c, 0};
}
// Whether p is inside the block grown by `grow`.
inline bool inside(const Block& b, double grow, Vec p)
{
    const Vec l = toLocal(b, p);
    return std::fabs(l.x) < b.hx + grow - kEdge && std::fabs(l.y) < b.hy + grow - kEdge;
}
// Whether the segment passes through the inside of the block grown by `grow`.
inline bool crosses(const Block& b, double grow, Vec a, Vec c)
{
    const Vec la = toLocal(b, a), lc = toLocal(b, c);
    const double h[2] = {b.hx + grow - kEdge, b.hy + grow - kEdge};
    const double p[2] = {la.x, la.y}, q[2] = {lc.x, lc.y};
    double t0 = 0, t1 = 1;
    for (int k = 0; k < 2; ++k)
    {
        const double d = q[k] - p[k];
        if (std::fabs(d) < 1e-12)
        {
            if (std::fabs(p[k]) >= h[k])
                return false;
            continue;
        }
        double ta = (-h[k] - p[k]) / d, tb = (h[k] - p[k]) / d;
        if (ta > tb)
            std::swap(ta, tb);
        t0 = std::max(t0, ta), t1 = std::min(t1, tb);
        if (t0 >= t1 - 1e-9)
            return false;
    }
    return true;
}
// Whether two rectangles overlap (separating axis test).
inline bool overlap(const Block& a, const Block& b)
{
    const auto axis = [](const Block& k, int i) {
        const double r = k.yaw * kPi / 180;
        return i == 0 ? Vec{std::cos(r), std::sin(r), 0} : Vec{-std::sin(r), std::cos(r), 0};
    };
    const Vec d = b.at - a.at;
    for (const Block* k : {&a, &b})
        for (int i = 0; i < 2; ++i)
        {
            const Vec u = axis(*k, i);
            const auto radius = [&](const Block& o) {
                return o.hx * std::fabs(dot(u, axis(o, 0))) + o.hy * std::fabs(dot(u, axis(o, 1)));
            };
            if (std::fabs(dot(d, u)) > radius(a) + radius(b))
                return false;
        }
    return true;
}
inline const std::vector<Block>& fixed()
{
    static const std::vector<Block> all = blocks();
    return all;
}

// The index of the nearest body in the corridor from `here` towards `to`, or -1. A body he already stands in is ignored:
// he can only leave it.
inline int blockerAhead(Vec here, Vec to, const std::vector<Block>& bodies)
{
    const double d = distance(here, to);
    if (d < 1.6) // a leg this short is as good as done: startLeg skips it too
        return -1;
    const double len = std::min(kLookAhead, d), yaw = heading(here, to), r = yaw * kPi / 180;
    const Block corridor{here + Vec{std::cos(r), std::sin(r), 0} * (len / 2), yaw, len / 2, kHalfWidth};
    int best = -1;
    double nearest = 1e18;
    for (size_t i = 0; i < bodies.size(); ++i)
    {
        if (inside(bodies[i], 0, here) || !overlap(corridor, bodies[i]))
            continue;
        const double e = distance(here, bodies[i].at);
        if (e < nearest)
            nearest = e, best = int(i);
    }
    return best;
}

struct Route
{
    bool ok = false;
    std::vector<Vec> pts; // the corners to walk to, ending at the goal
    double length = 0;
};

// Whether a straight segment is open. An end inside the gap of a block may leave or arrive, but not cut into the block.
inline bool open(const std::vector<Block>& obs, Vec a, Vec b)
{
    for (const Block& o : obs)
    {
        const bool in = inside(o, kGap, a) || inside(o, kGap, b);
        if (crosses(o, in ? kCore : kGap, a, b))
            return false;
    }
    return true;
}

// The shortest way from one point to another round the blocks and `extra`: a visibility graph on the corners.
inline Route plan(Vec from, Vec to, const std::vector<Block>& extra = {})
{
    from = ground(from), to = ground(to);
    std::vector<Block> obs = fixed();
    obs.insert(obs.end(), extra.begin(), extra.end());
    Route r;
    if (open(obs, from, to))
    {
        r.ok = true, r.pts = {to}, r.length = distance(from, to);
        return r;
    }
    std::vector<Vec> n{from, to};
    for (const Block& o : obs)
        for (const double sx : {-1., 1.})
            for (const double sy : {-1., 1.})
            {
                const Vec c = toWorld(o, sx * (o.hx + kGap + 1), sy * (o.hy + kGap + 1));
                bool outside = true;
                for (const Block& q : obs)
                    outside = outside && !inside(q, kGap, c);
                if (outside)
                    n.push_back(c);
            }
    const size_t count = n.size();
    std::vector<double> best(count, 1e18);
    std::vector<int> prev(count, -1);
    std::vector<bool> done(count, false);
    best[0] = 0;
    for (size_t round = 0; round < count; ++round)
    {
        size_t u = count;
        for (size_t i = 0; i < count; ++i)
            if (!done[i] && best[i] < 1e17 && (u == count || best[i] < best[u]))
                u = i;
        if (u == count || u == 1)
            break;
        done[u] = true;
        for (size_t v = 0; v < count; ++v)
            if (!done[v] && best[u] + distance(n[u], n[v]) < best[v] && open(obs, n[u], n[v]))
                best[v] = best[u] + distance(n[u], n[v]), prev[v] = int(u);
    }
    if (best[1] > 1e17)
        return r;
    for (int i = 1; i > 0; i = prev[i])
        r.pts.insert(r.pts.begin(), n[i]);
    r.ok = true, r.length = best[1];
    return r;
}

// A prop he can handle: in the yard and not inside a real block (a cot, a trough) where he could never stand next to it.
inline bool reachable(Vec at)
{
    if (!inYard(at))
        return false;
    for (const Block& b : fixed())
        if (inside(b, 0, at))
            return false;
    return true;
}

// Where he stands to handle something at `point`: kArm away, on the side with the shortest clear way from `from`,
// off the blocks and off `bodies`.
inline Vec standFor(Vec point, Vec from, const std::vector<Block>& bodies = {})
{
    struct Cand
    {
        Vec p;
        double d;
    };
    std::vector<Cand> c;
    // A body on top of the spot must not push him onto a block: with bodies in the way he waits for them to move instead.
    for (int pass = 0; pass < 2 && c.empty(); ++pass)
        for (int i = 0; i < 24; ++i)
        {
            const double r = i * 15 * kPi / 180;
            const Vec p = ground(point + Vec{std::cos(r), std::sin(r), 0} * kArm);
            bool bad = false;
            for (const Block& b : fixed())
                bad = bad || inside(b, kGirth - 6, p);
            for (const Block& b : bodies)
                bad = bad || (!pass && inside(b, 20, p));
            if (!bad)
                c.push_back({p, distance(p, from)});
        }
    if (c.empty())
        return ground(point + unit(from - point) * kArm);
    std::sort(c.begin(), c.end(), [](const Cand& a, const Cand& b) { return a.d < b.d; });
    Vec chosen = c[0].p;
    double length = 1e18;
    for (size_t i = 0; i < c.size() && i < 4; ++i)
    {
        const Route r = plan(from, c[i].p);
        if (r.ok && r.length < length)
            length = r.length, chosen = c[i].p;
    }
    return chosen;
}

// A free point by his feet, in front of him if he can.
inline Vec freePoint(Vec here, double yaw, const std::vector<Block>& bodies)
{
    for (int i = 0; i < 12; ++i)
    {
        const double r = (yaw + (i % 2 ? 1 : -1) * ((i + 1) / 2) * 30) * kPi / 180;
        const Vec p = ground(here + Vec{std::cos(r), std::sin(r), 0} * 45);
        bool bad = false;
        for (const Block& b : fixed())
            bad = bad || inside(b, 16, p);
        for (const Block& b : bodies)
            bad = bad || inside(b, 16, p);
        if (!bad)
            return p;
    }
    return ground(here);
}
} // namespace path

class Day
{
public:
    State state;
    std::vector<State>* trail = nullptr; // when set, every act that starts is appended (for tests and debugging)

    // Starts the day at a chore, standing on the doorstep, or asleep for Sleep and Wake. Fence starts at Haul because the
    // toolbox is at home.
    void begin(double now, Chore first = Chore::Sleep)
    {
        if (first == Chore::Fence)
            first = Chore::Haul;
        started_ = true;
        reset();
        chore_ = first;
        day_ = state.day;
        const int c = int(first);
        fed_ = c >= int(Chore::Apples) && first != Chore::Wake;
        mended_ = c >= int(Chore::Lunch);
        if (first == Chore::Sleep)
            fed_ = mended_ = true;
        const bool bed = first == Chore::Sleep || first == Chore::Wake;
        State base;
        base.chore = first, base.since = now, base.day = day_, base.fed = fed_, base.mended = mended_;
        base.from = base.to = bed ? kCot : kDoorstep.at;
        base.yawFrom = base.yaw = bed ? kLyingYaw : kDoorstep.yaw;
        base.act = bed ? Act::Rest : Act::Look;
        base.gaze = base.from;
        state = base;
        onCot_ = true;
        std::vector<Order> ignored;
        if (bed)
        {
            load(first, nominal(), now, true);
            decide(now, nominal(), ignored);
        }
        else
        {
            base_ = base;
            startFresh(now, nominal());
            fresh_ = true; // the first step looks again, with what is really there
        }
    }

    // Call every tick. Returns the orders to carry out, usually none.
    std::vector<Order> step(double now, const Seen& seen)
    {
        std::vector<Order> out;
        if (!started_)
            begin(now);
        if (fresh_)
        {
            fresh_ = false;
            startFresh(std::max(base_.since, now - .25), seen);
        }
        for (int guard = 0; guard < 64; ++guard)
        {
            const double end = state.since + duration(state);
            if (now >= end)
            {
                // A prop taken from his hands as the act ends must not be put down.
                const double t0 = std::max(end, now - .25);
                if (carry_ != kNothing && seen.props[carry_].lost && lost(t0, seen, out))
                    continue;
                decide(t0, seen, out);
            }
            else if (!monitor(now, seen, out))
                break;
        }
        return out;
    }

private:
    using Orders = std::vector<Order>;
    enum class Stage : uint8_t
    {
        Fresh,    // the job has just opened
        Looking,  // the Look before a trip, or the one before a refusal
        Walking,  // a Walk leg
        WaitProp, // Wait for a prop in a horse's mouth
        WaitBody, // Wait for a body in the corridor
        Acting,   // the act that closes the job
        Dumping,  // setting down what he carries before he gives up the chore
        Giving,   // GiveUp
    };
    enum class Then : uint8_t
    {
        Skip,    // drop this prop's jobs and go on
        Abandon, // drop the chore
    };
    enum class Issue : uint8_t
    {
        None,
        Outside,
        Held,
        Moved,
    };
    struct Job
    {
        enum Kind : uint8_t
        {
            Fetch,  // walk to a prop and pick it up
            Place,  // walk to a point and put the carried prop down
            Stand,  // walk to a spot and do `act` there
            Glance, // look at `at`
            Refuse, // look at `at`, then give up
        } kind = Glance;
        int prop = kNothing;
        Vec at;        // Place: where it goes. Stand: where he stands. Glance and Refuse: what he looks at
        Vec put;       // Place: the prop's middle for the order
        double yaw = 0;
        Vec focus;     // Stand: what he looks at while he acts
        Act act = Act::Look;
        bool still = false, crate = false;
        int group = 0; // jobs that stand or fall together
    };
    struct Trip
    {
        std::vector<Vec> pts;
        size_t leg = 0;
        Vec stand, dest, expect;
        int moves = 0, detours = 0;
        double waited = 0; // seconds spent waiting for this prop so far
        std::vector<Block> around; // bodies the current detour already goes round
    };

    bool started_ = false, fresh_ = false, open_ = false, refuse_ = false, abandoned_ = false, onCot_ = true;
    State base_;
    Chore chore_ = Chore::Sleep;
    std::vector<Job> jobs_;
    size_t job_ = 0;
    Stage stage_ = Stage::Fresh;
    Then then_ = Then::Skip;
    Trip trip_;
    double jobStart_ = 0, choreStart_ = 0, waitSince_ = 0, clearSince_ = -1;
    uint8_t carry_ = kNothing;
    bool fed_ = false, mended_ = false;
    int day_ = 0, group_ = 0;
    unsigned skipped_ = 0;
    Vec dump_;

    void reset()
    {
        jobs_.clear(), job_ = 0, open_ = refuse_ = abandoned_ = false, stage_ = Stage::Fresh, trip_ = {}, carry_ = kNothing, skipped_ = 0;
        fresh_ = false;
    }
    // Props where they live, for the first Look before the first real tick.
    static Seen nominal()
    {
        Seen s;
        for (int p = 0; p < kProps; ++p)
            s.props[p].at = home(p) + Vec{0, 0, extent(p).z};
        return s;
    }

    // ---- starting acts
    State make(double t0, Act act, Vec to, double yaw, Vec gaze, uint8_t target) const
    {
        State n;
        n.chore = chore_, n.act = act, n.since = std::max(t0, state.since);
        n.from = place(state, n.since), n.to = to;
        n.yawFrom = facing(state, n.since), n.yaw = yaw;
        n.strode = strode(state, n.since);
        n.gaze = gaze, n.target = target, n.carrying = carry_;
        n.fed = fed_, n.mended = mended_, n.day = day_;
        return n;
    }
    bool start(const State& n)
    {
        state = n;
        if (trail)
            trail->push_back(n);
        return true;
    }
    bool still(double t0, Act act, double yaw, Vec gaze, uint8_t target)
    {
        State n = make(t0, act, {}, yaw, gaze, target);
        n.to = n.from;
        return start(n);
    }
    Vec here(double t) const { return place(state, std::max(t, state.since)); }
    double turnTo(double t, Vec p) const
    {
        const Vec h = here(t);
        return distance(h, p) > 1 ? heading(h, p) : facing(state, std::max(t, state.since));
    }
    bool look(double t0, Vec toward, Vec gaze, uint8_t target, Stage next)
    {
        stage_ = next;
        return still(t0, Act::Look, turnTo(t0, toward), path::ground(gaze), target);
    }
    uint8_t tripTarget() const
    {
        const Job& j = jobs_[job_];
        return j.prop != kNothing ? uint8_t(j.prop) : carry_;
    }
    bool tripLook(double t0)
    {
        while (trip_.leg < trip_.pts.size() && distance(here(t0), trip_.pts[trip_.leg]) < 1.5) // face the leg that startLeg will walk
            ++trip_.leg;
        return look(t0, trip_.leg < trip_.pts.size() ? trip_.pts[trip_.leg] : trip_.stand, trip_.dest, tripTarget(), Stage::Looking);
    }
    bool giveUp(double t0, Then then)
    {
        then_ = then, stage_ = Stage::Giving;
        return still(t0, Act::GiveUp, facing(state, std::max(t0, state.since)), state.gaze, kNothing);
    }
    bool waitProp(double t0, const Seen& seen)
    {
        const Vec at = seen.props[jobs_[job_].prop].at;
        stage_ = Stage::WaitProp, waitSince_ = t0;
        return still(t0, Act::Wait, turnTo(t0, at), path::ground(at), uint8_t(jobs_[job_].prop));
    }
    bool waitBody(double t0, Vec body, Vec toward)
    {
        stage_ = Stage::WaitBody, waitSince_ = t0, clearSince_ = -1;
        return still(t0, Act::Wait, turnTo(t0, toward), path::ground(body), kNothing);
    }
    bool refuseLook(double t0, const Seen& seen)
    {
        refuse_ = true;
        trip_.pts.clear(), trip_.leg = 0;
        const Vec at = seen.props[jobs_[job_].prop].at;
        return look(t0, at, at, uint8_t(jobs_[job_].prop), Stage::Looking);
    }

    // ---- planning one trip
    void approach(const Seen& seen, double t)
    {
        const Job& j = jobs_[job_];
        const Vec h = here(t);
        switch (j.kind)
        {
        case Job::Fetch:
        {
            const Vec p = seen.props[j.prop].at;
            trip_.expect = p, trip_.dest = path::ground(p), trip_.stand = path::standFor(p, h, seen.bodies);
            break;
        }
        case Job::Place:
            trip_.dest = path::ground(j.at);
            trip_.stand = j.crate ? kAtCrate.at : path::standFor(j.at, h, seen.bodies);
            break;
        default:
            trip_.dest = trip_.stand = j.at;
            break;
        }
    }
    void route(double t, const std::vector<Block>& extra, Vec goal)
    {
        const path::Route r = path::plan(here(t), goal, extra);
        trip_.around.clear();
        trip_.pts = r.ok ? r.pts : std::vector<Vec>{goal};
        trip_.leg = 0;
    }
    // A fresh Look and route to the same job: its prop moved, or it was dropped.
    bool replan(double t0, const Seen& seen, bool count)
    {
        if (count && ++trip_.moves > kMaxMoves)
            return giveUp(t0, Then::Skip);
        approach(seen, t0);
        refuse_ = false;
        route(t0, {}, trip_.stand);
        return tripLook(t0);
    }
    Issue issue(const Seen& seen) const
    {
        const Seen::Thing& p = seen.props[jobs_[job_].prop];
        if (!path::reachable(p.at))
            return Issue::Outside;
        if (p.held)
            return Issue::Held;
        return distance(p.at, trip_.expect) > kSlack ? Issue::Moved : Issue::None;
    }
    // Reacts to what the horses did to the prop he is fetching. `boundary` is true when an act has just ended.
    bool fetchWatch(double t, const Seen& seen, bool boundary)
    {
        if (jobs_[job_].kind != Job::Fetch || (stage_ == Stage::Looking && refuse_))
            return false;
        switch (issue(seen))
        {
        case Issue::Outside: return refuseLook(t, seen);
        case Issue::Moved: return replan(t, seen, true);
        case Issue::Held:
            if (stage_ == Stage::WaitBody)
                return false;
            if (stage_ == Stage::Looking ? boundary : distance(here(t), seen.props[jobs_[job_].prop].at) <= kNear)
                return waitProp(t, seen);
            return false;
        case Issue::None: break;
        }
        return false;
    }

    // The body in the way of a leg. One the detour already goes round, and has not moved, only counts if the leg really cuts it.
    int blocker(Vec h, Vec to, const Seen& seen) const
    {
        std::vector<Block> rest;
        std::vector<int> index;
        for (size_t i = 0; i < seen.bodies.size(); ++i)
        {
            const Block& b = seen.bodies[i];
            bool known = false;
            for (const Block& a : trip_.around)
                known |= distance(a.at, b.at) < 5 && std::fabs(wrap(a.yaw - b.yaw)) < 2;
            if (known && !path::crosses(b, kGirth - 5, h, to))
                continue;
            rest.push_back(b), index.push_back(int(i));
        }
        const int k = path::blockerAhead(h, to, rest);
        return k < 0 ? -1 : index[size_t(k)];
    }
    // ---- the legs of a trip
    bool startLeg(double t0, const Seen& seen, Orders& out)
    {
        const Vec h = here(t0);
        while (trip_.leg < trip_.pts.size() && distance(h, trip_.pts[trip_.leg]) < 1.5)
            ++trip_.leg;
        if (trip_.leg >= trip_.pts.size())
            return arrive(t0, seen, out);
        const Vec to = trip_.pts[trip_.leg];
        const int b = blocker(h, to, seen);
        if (b >= 0)
            return waitBody(t0, seen.bodies[b].at, to);
        stage_ = Stage::Walking;
        return start(make(t0, Act::Walk, to, heading(h, to), path::ground(trip_.dest), tripTarget()));
    }
    bool go(double t0, const Seen& seen, Orders& out)
    {
        if (fetchWatch(t0, seen, true))
            return true;
        return startLeg(t0, seen, out);
    }

    // ---- the act that closes a job
    bool arrive(double t0, const Seen& seen, Orders& out)
    {
        const Job& j = jobs_[job_];
        const Vec h = here(t0);
        stage_ = Stage::Acting;
        switch (j.kind)
        {
        case Job::Fetch:
        {
            const Seen::Thing& p = seen.props[j.prop];
            stage_ = Stage::Walking;
            switch (issue(seen))
            {
            case Issue::Outside: return refuseLook(t0, seen);
            case Issue::Held: return waitProp(t0, seen);
            case Issue::Moved: return replan(t0, seen, true);
            case Issue::None: break;
            }
            if (distance(h, p.at) > kArm + kSlack)
                return replan(t0, seen, true);
            stage_ = Stage::Acting;
            carry_ = uint8_t(j.prop);
            out.push_back({Order::Take, j.prop, p.at, false});
            return still(t0, Act::Take, heading(h, p.at), path::ground(p.at), uint8_t(j.prop));
        }
        case Job::Place:
            return still(t0, Act::Put, heading(h, j.at), path::ground(j.at), uint8_t(j.prop));
        case Job::Stand:
        {
            if (j.act == Act::Pour)
                fed_ = true;
            State n = make(t0, j.act, h, j.yaw, j.focus, j.act == Act::Pour ? carry_ : uint8_t(kNothing));
            n.to = j.act == Act::Rise ? kDoorstep.at : j.act == Act::LieDown ? kCot : n.from;
            return start(n);
        }
        default: break;
        }
        return giveUp(t0, Then::Abandon);
    }
    void complete(Orders& out)
    {
        const Job& j = jobs_[job_];
        switch (state.act)
        {
        case Act::Put:
            out.push_back({Order::Put, j.prop, j.put, j.still});
            carry_ = kNothing;
            break;
        case Act::Hammer: mended_ = true; break;
        case Act::LieDown: onCot_ = true; break;
        case Act::Rise: onCot_ = false; break;
        default: break;
        }
        ++job_, open_ = false;
    }

    // ---- what to do next
    bool openJob(double t0, const Seen& seen, Orders& out)
    {
        const Job& j = jobs_[job_];
        const Vec h = here(t0);
        if (j.kind == Job::Glance)
            return look(t0, j.at, j.at, kNothing, Stage::Acting);
        if (j.kind == Job::Refuse)
        {
            refuse_ = true;
            return look(t0, j.at, j.at, kNothing, Stage::Looking);
        }
        approach(seen, t0);
        if (j.kind == Job::Fetch && !path::reachable(seen.props[j.prop].at))
            return refuseLook(t0, seen);
        if (distance(h, trip_.stand) <= 3)
            return arrive(t0, seen, out);
        route(t0, {}, trip_.stand);
        return tripLook(t0);
    }
    bool resolveBody(double t0, const Seen& seen)
    {
        if (trip_.detours >= kMaxDetours)
            return abandon(t0, seen);
        std::vector<Block> solid;
        const Vec h = here(t0);
        for (const Block& b : seen.bodies)
            if (!path::inside(b, 0, h))
                solid.push_back(b);
        const path::Route r = path::plan(h, trip_.stand, solid);
        if (!r.ok)
            return abandon(t0, seen);
        ++trip_.detours;
        trip_.pts = r.pts, trip_.leg = 0, trip_.around = solid;
        return tripLook(t0);
    }
    // After a wait for a prop: true if he started something.
    bool resolveProp(double t0, const Seen& seen)
    {
        const Seen::Thing& p = seen.props[jobs_[job_].prop];
        if (!path::reachable(p.at))
            return refuseLook(t0, seen);
        const double total = trip_.waited + (t0 - waitSince_);
        if (!p.held)
        {
            trip_.waited = total;
            return replan(t0, seen, false);
        }
        return total >= kPatience - 1e-6 ? giveUp(t0, Then::Skip) : false;
    }
    // Puts down what he carries, then gives up the whole chore.
    bool abandon(double t0, const Seen& seen)
    {
        if (carry_ == kNothing)
            return giveUp(t0, Then::Abandon);
        const Vec h = here(t0);
        dump_ = path::freePoint(h, facing(state, std::max(t0, state.since)), seen.bodies);
        stage_ = Stage::Dumping;
        return still(t0, Act::Put, heading(h, dump_), dump_, carry_);
    }

    void decide(double t0, const Seen& seenNow, Orders& out)
    {
        // Orders from this very step are not in what the caller saw yet: a prop he just put down is already there.
        Seen adjusted;
        size_t applied = 0;
        for (int guard = 0; guard < 64; ++guard)
        {
            if (applied != out.size())
            {
                adjusted = seenNow, applied = out.size();
                for (const Order& o : out)
                    if (o.what == Order::Put)
                        adjusted.props[o.prop].at = o.at;
            }
            const Seen& seen = applied ? adjusted : seenNow;
            if (!open_)
            {
                if (job_ >= jobs_.size())
                {
                    if (chore_ != Chore::Apples || abandoned_ || !nextApple(seen, t0))
                        endChore(seen, t0, out);
                    continue;
                }
                open_ = true, jobStart_ = t0, stage_ = Stage::Fresh, trip_ = {}, refuse_ = false;
            }
            bool started = false;
            switch (stage_)
            {
            case Stage::Fresh: started = openJob(t0, seen, out); break;
            case Stage::Looking:
                started = refuse_ ? giveUp(t0, Then::Skip) : go(t0, seen, out);
                break;
            case Stage::Walking:
                ++trip_.leg;
                started = go(t0, seen, out);
                break;
            case Stage::WaitProp: started = resolveProp(t0, seen) || giveUp(t0, Then::Skip); break;
            case Stage::WaitBody:
                started = blocker(here(t0), trip_.pts[trip_.leg], seen) < 0 ? startLeg(t0, seen, out) : resolveBody(t0, seen);
                break;
            case Stage::Acting: complete(out); break;
            case Stage::Dumping:
                out.push_back({Order::Put, int(state.target), dump_ + Vec{0, 0, extent(state.target).z}, false});
                carry_ = kNothing;
                started = giveUp(t0, Then::Abandon);
                break;
            case Stage::Giving:
                if (then_ == Then::Abandon)
                    job_ = jobs_.size(), abandoned_ = true;
                else
                {
                    const int g = jobs_[job_].group;
                    jobs_.erase(std::remove_if(jobs_.begin() + long(job_), jobs_.end(), [g](const Job& k) { return k.group == g; }),
                                jobs_.end());
                }
                open_ = false;
                break;
            }
            if (started)
                return;
        }
        // Unreachable unless the chores are all empty. Never leave an act running past its end.
        giveUp(t0, Then::Abandon);
    }

    // ---- while an act runs
    bool monitor(double now, const Seen& seen, Orders& out)
    {
        if (carry_ != kNothing && seen.props[carry_].lost)
            return lost(now, seen, out);
        if (!open_)
            return false;
        const bool busy = stage_ == Stage::Looking || stage_ == Stage::Walking || stage_ == Stage::WaitProp || stage_ == Stage::WaitBody;
        if (busy && (now - jobStart_ > kJobBudget || now - choreStart_ > kChoreBudget))
            return abandon(now, seen);
        if (busy && stage_ != Stage::WaitProp && fetchWatch(now, seen, false))
            return true;
        const Job& j = jobs_[job_];
        switch (stage_)
        {
        case Stage::WaitProp:
        {
            const bool freed = !seen.props[j.prop].held || !path::reachable(seen.props[j.prop].at);
            if (freed || trip_.waited + (now - waitSince_) >= kPatience - 1e-6)
                return resolveProp(now, seen);
            return false;
        }
        case Stage::Walking:
        {
            const Vec to = trip_.pts[trip_.leg];
            const int b = blocker(here(now), to, seen);
            return b >= 0 && waitBody(now, seen.bodies[b].at, to);
        }
        case Stage::WaitBody:
        {
            const int b = blocker(here(now), trip_.pts[trip_.leg], seen);
            if (b >= 0)
                return clearSince_ = -1, false;
            if (clearSince_ < 0)
                clearSince_ = now;
            return now - clearSince_ >= kClearFor && startLeg(now, seen, out);
        }
        default: return false;
        }
    }
    // The prop he carries was taken from his hands. It is no longer his: no order, and he fetches it again.
    bool lost(double now, const Seen& seen, Orders& out)
    {
        const uint8_t was = carry_;
        carry_ = kNothing;
        if (!open_ || stage_ == Stage::Giving)
            return false;
        if (stage_ == Stage::Dumping)
            return giveUp(now, Then::Abandon);
        const Job cur = jobs_[job_];
        if (cur.kind == Job::Fetch)
            return replan(now, seen, false);
        Job f;
        f.kind = Job::Fetch, f.prop = was, f.group = cur.group;
        jobs_.insert(jobs_.begin() + long(job_), f);
        open_ = false;
        decide(now, seen, out);
        return true;
    }

    // ---- the chores
    Job fetch(int prop, int g) const
    {
        Job j;
        j.kind = Job::Fetch, j.prop = prop, j.group = g;
        return j;
    }
    Job put(int prop, Vec at, bool still, int g) const
    {
        Job j;
        j.kind = Job::Place, j.prop = prop, j.at = path::ground(at), j.put = at + Vec{0, 0, extent(prop).z}, j.still = still, j.group = g;
        return j;
    }
    Job stand(Spot s, Act act, Vec focus, double yaw, int g) const
    {
        Job j;
        j.kind = Job::Stand, j.at = s.at, j.yaw = yaw, j.act = act, j.focus = focus, j.group = g;
        return j;
    }
    Job glance(Vec at, bool refuse, int g) const
    {
        Job j;
        j.kind = refuse ? Job::Refuse : Job::Glance, j.at = at, j.group = g;
        return j;
    }
    bool nextApple(const Seen& seen, double t0)
    {
        int best = -1;
        double nearest = 1e18;
        const Vec h = here(t0);
        for (int i = Apple1; i <= Apple3; ++i)
        {
            const Vec at = seen.props[i].at;
            if ((skipped_ >> i & 1) || !path::reachable(at) || length(at - crated(i)) <= kSlack)
                continue;
            if (distance(h, at) < nearest)
                nearest = distance(h, at), best = i;
        }
        if (best < 0)
            return false;
        skipped_ |= 1u << best; // each apple gets one try per chore
        const int g = ++group_;
        Job p;
        p.kind = Job::Place, p.prop = best, p.at = path::ground(crated(best)), p.put = crated(best), p.still = true, p.crate = true;
        p.group = g;
        jobs_.clear(), job_ = 0;
        jobs_ = {fetch(best, g), p};
        return true;
    }
    void load(Chore c, const Seen& seen, double t0, bool fromBegin = false)
    {
        chore_ = c, jobs_.clear(), job_ = 0, open_ = false, abandoned_ = false, choreStart_ = t0;
        const int g = ++group_;
        switch (c)
        {
        case Chore::Wake:
            ++day_;
            if (onCot_)
                jobs_.push_back(stand({kCot, 0}, Act::Rise, kYard, kDoorstep.yaw, g));
            jobs_.push_back(glance(kYard, false, g));
            break;
        case Chore::Feed:
            jobs_ = {fetch(Bucket, g), stand(kAtTrough, Act::Pour, kTrough, kAtTrough.yaw, g), put(Bucket, home(Bucket), true, g)};
            break;
        case Chore::Apples: skipped_ = 0, nextApple(seen, t0); break;
        case Chore::Haul: jobs_ = {fetch(Toolbox, g), put(Toolbox, kToolsAtFence, true, g)}; break;
        case Chore::Fence:
            if (distance(seen.props[Toolbox].at, kAtFence.at) <= 150)
                jobs_ = {stand(kAtFence, Act::Hammer, kLooseBay, kAtFence.yaw, g)};
            else
                jobs_ = {glance(kLooseBay, true, g)};
            break;
        case Chore::Lunch:
        {
            const double r = kAtStump.yaw * path::kPi / 180;
            jobs_ = {stand(kAtStump, Act::Eat, kAtStump.at + Vec{std::cos(r), std::sin(r), 0} * kArm, kAtStump.yaw, g)};
            break;
        }
        case Chore::Tidy:
            for (const int p : {int(Toolbox), int(Bucket)})
                if (distance(seen.props[p].at, home(p)) > kSlack)
                {
                    const int k = ++group_;
                    jobs_.push_back(fetch(p, k));
                    jobs_.push_back(put(p, home(p), true, k));
                }
            break;
        case Chore::Sleep:
            if (!fromBegin)
                jobs_.push_back(stand(kDoorstep, Act::LieDown, kCot, kLyingYaw, g));
            jobs_.push_back(stand({kCot, 0}, Act::Rest, kCot, kLyingYaw, g));
            break;
        }
    }
    // The night: the apples in the crate go home, the trough empties and the rail works loose.
    void night(const Seen& seen, Orders& out)
    {
        for (int i = Apple1; i <= Apple3; ++i)
            if (!seen.props[i].held && length(seen.props[i].at - crated(i)) <= kSlack)
                out.push_back({Order::Put, i, home(i) + Vec{0, 0, extent(i).z}, true});
        fed_ = mended_ = false;
    }
    void endChore(const Seen& seen, double t0, Orders& out)
    {
        if (chore_ == Chore::Sleep)
            night(seen, out);
        load(after(chore_), seen, t0);
    }
    // The first act of a chore that starts on the doorstep: a Look at what he does first.
    void startFresh(double t0, const Seen& seen)
    {
        const Chore first = chore_;
        reset();
        state = base_;
        load(first, seen, t0);
        if (jobs_.empty() || (jobs_[0].kind != Job::Fetch && jobs_[0].kind != Job::Place && jobs_[0].kind != Job::Stand))
            jobs_.insert(jobs_.begin(), glance(kYard, false, ++group_));
        Orders ignored;
        decide(t0, seen, ignored);
    }
};
} // namespace george
