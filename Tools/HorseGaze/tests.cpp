// Offline checks for the gaze. Run with Tools/HorseGaze/build.sh.
#include "Features/HorseGaze/Gaze.h"
#include <cstdio>

using namespace horsegaze;

static int failures = 0;
#define EXPECT(cond)                                                                       \
    do                                                                                     \
        if (!(cond))                                                                       \
        {                                                                                  \
            std::fprintf(stderr, "%s:%d: EXPECT failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                    \
        }                                                                                  \
    while (0)

static bool within(double a, double b, double tolerance = .01) { return std::abs(a - b) <= tolerance; }

// The head chain of the Naqeeb rig at rest (component space, cm), with stand-ins for the body.
static std::vector<Joint> rig()
{
    return {
        {"Root", -1, {2.2, 0, .9}},
        {"Pelvis", 0, {71.1, 0, 138.7}},
        {"Spine", 1, {33.3, 0, 142.2}},
        {"Chest", 2, {-20, 0, 142.7}},
        {"Neck", 3, {-52.4, 0, 150.2}},
        {"Poll", 4, {-81.3, 0, 186.7}},
        {"Head", 5, {-110.2, 0, 203.6}},
        {"Ear_L", 6, {-114.7, 8, 215.1}},
        {"Ear_R", 6, {-122.2, -8, 215.1}},
    };
}

// Whole turns of every joint after a pose, parents first, as NaqeebAnim applies them.
static std::vector<Quat> wholeTurns(const std::vector<Joint>& joints, const std::vector<BoneTurn>& turns)
{
    std::vector<Quat> whole(joints.size());
    for (size_t i = 0; i < joints.size(); ++i)
    {
        Quat q = joints[i].parent < 0 ? Quat{} : whole[size_t(joints[i].parent)];
        for (const BoneTurn& t : turns)
            if (t.joint == int(i))
                q = t.turn * q;
        whole[i] = q;
    }
    return whole;
}

// Where the muzzle points relative to the body. The model faces -X; the horse's right is -Y.
static Aim pointing(Quat q)
{
    const Vec m = q.turn({-1, 0, 0});
    constexpr double toDeg = 180 / 3.14159265358979;
    return {std::atan2(-m.y, -m.x) * toDeg, std::asin(std::clamp(m.z, -1.0, 1.0)) * toDeg};
}

static void clamps()
{
    EXPECT(clampAim({170, -90}) == (Aim{kMaxYaw, kMinPitch}));
    EXPECT(clampAim({-170, 90}) == (Aim{-kMaxYaw, kMaxPitch}));
    EXPECT(clampAim({NAN, 5}) == Aim{});
    EXPECT(clampAim({5, INFINITY}) == Aim{});
    EXPECT(clampAim({20, -5}) == (Aim{20, -5}));
    EXPECT(quantize({12.4, -7.6}) == (Aim{12, -8}));
    EXPECT(quantize({300, 0}) == (Aim{kMaxYaw, 0}));
}

static void steering()
{
    Aim a;
    a = steer(a, 4, 0);
    EXPECT(within(a.yaw, 4 * kMouseDegrees));
    a = steer(a, 0, 2);
    EXPECT(within(a.pitch, 2 * kMouseDegrees)); // mouse up looks up
    for (int i = 0; i < 100; ++i)
        a = steer(a, 50, -50);
    EXPECT(a == (Aim{kMaxYaw, kMinPitch}));
    // Turning back from the stop takes effect at once, without unwinding the excess.
    a = steer(a, -1, 0);
    EXPECT(within(a.yaw, kMaxYaw - kMouseDegrees));
    EXPECT(steer({10, 0}, NAN, 3) == (Aim{10, 0}));
}

static void pointingAt()
{
    EXPECT(within(toward(0, 0, 100, 0).yaw, 90));  // +Y is the right of a horse facing +X
    EXPECT(within(toward(0, 0, -100, 0).yaw, -90));
    EXPECT(within(toward(90, 0, 100, 0).yaw, 0));   // facing +Y already
    EXPECT(within(toward(170, -100, -20, 0).yaw, 21.31, .05)); // wraps the short way round
    EXPECT(within(toward(0, 100, 0, 100).pitch, 45));
    EXPECT(toward(0, 0, 0, 0) == Aim{});
}

static void easing()
{
    Follow f;
    f.step({60, 0}, 1. / 60);
    for (int i = 0; i < 5; ++i)
        f.step({60, 0}, 1. / 60);
    // The head leads, the neck follows, the ears trail.
    EXPECT(f.head.yaw > f.neck.yaw && f.neck.yaw > f.ears.yaw && f.ears.yaw > 0);
    for (int i = 0; i < 180; ++i)
        f.step({60, 0}, 1. / 60);
    EXPECT(within(f.shown().yaw, 60, .5));
    // Extreme targets never ease past the arc.
    for (int i = 0; i < 60; ++i)
        f.step({400, -400}, 1. / 60);
    EXPECT(f.head.yaw <= kMaxYaw && f.neck.pitch >= kMinPitch);
    // Released: home within a second and a half.
    double t = 0;
    while (!f.home() && t < 5)
        f.step({}, 1. / 60), t += 1. / 60;
    EXPECT(f.home() && t < 2.5);
    Follow g;
    for (int i = 0; i < 90; ++i)
        g.step({-50, 0}, 1. / 60);
    double shown = 0;
    for (t = 0; t < 1.5; t += 1. / 60)
        g.step({}, 1. / 60), shown = g.shown().yaw;
    EXPECT(std::abs(shown) < 1);
    // A late joiner sees the held look at once.
    Follow h;
    h.snap({-45, 10});
    EXPECT(within(h.shown().yaw, -45) && within(h.shown().pitch, 10));
    h.snap({200, 0});
    EXPECT(within(h.shown().yaw, kMaxYaw));
}

static void posing()
{
    Poser p;
    EXPECT(p.setup(rig()));
    Poser missing;
    auto partial = rig();
    partial.pop_back();
    EXPECT(!missing.setup(partial));
    EXPECT(missing.pose(Follow{}).empty());

    Follow f;
    EXPECT(p.pose(f).empty()); // nothing to add to the gait at rest

    for (Aim want : {Aim{60, 0}, Aim{-70, 0}, Aim{0, 15}, Aim{45, -20}, Aim{-30, 20}})
    {
        f.snap(want);
        const auto turns = p.pose(f);
        EXPECT(turns.size() == 5);
        const auto whole = wholeTurns(rig(), turns);
        const Aim head = pointing(whole[6]);
        EXPECT(within(head.yaw, want.yaw, .1) && within(head.pitch, want.pitch, .1));
        // The neck carries part of the turn and the body none of it.
        const Aim neck = pointing(whole[4]);
        EXPECT(within(neck.yaw, want.yaw * kNeckShare, .1));
        for (int body = 0; body < 4; ++body)
            EXPECT(within(whole[size_t(body)].w, 1, 1e-12));
        for (const BoneTurn& t : turns)
            EXPECT(t.still == 0 && t.shift.x == 0 && t.shift.y == 0 && t.shift.z == 0);
        // The ears swivel further than the head and lean forward.
        if (want.yaw != 0)
        {
            const Vec ear = whole[7].turn({-1, 0, 0});
            const double earYaw = std::atan2(-ear.y, -ear.x) * 180 / 3.14159265358979;
            EXPECT(std::abs(earYaw) > std::abs(head.yaw) && earYaw * want.yaw > 0);
            const Vec up = whole[7].turn({0, 0, 1});
            const Vec headUp = whole[6].turn({0, 0, 1});
            EXPECT(dot(up, whole[6].turn({-1, 0, 0})) > dot(headUp, whole[6].turn({-1, 0, 0})));
        }
    }
    // While turning, the head leads the neck.
    Follow moving;
    for (int i = 0; i < 6; ++i)
        moving.step({60, 0}, 1. / 60);
    const auto whole = wholeTurns(rig(), p.pose(moving));
    EXPECT(pointing(whole[6]).yaw - pointing(whole[5]).yaw > pointing(whole[5]).yaw - pointing(whole[4]).yaw);
}

// A slow link delivers the answer after the retry has gone, and the server can drop a request.
// The rider must still learn that its look arrived, or it never gives the look back.
static void answers()
{
    for (int roundTrip = 1; roundTrip <= 40; ++roundTrip) // tenths of a second
        for (int dropped = 0; dropped <= 3; ++dropped)
        {
            Request r;
            std::vector<std::pair<int, std::uint8_t>> replies; // when each arrives, and its number
            int sent = 0, tick = 0;
            const auto send = [&](bool sameLook) {
                r.send(sameLook);
                if (sent++ >= dropped)
                    replies.push_back({tick + roundTrip, r.number});
            };
            send(false);
            while (r.waiting && tick < 200)
            {
                ++tick;
                r.age += .1;
                for (const auto& [at, number] : replies)
                    if (at == tick)
                        r.answer(number);
                if (r.due())
                    send(true);
            }
            EXPECT(!r.waiting);
            // Answered by the first request that got through, not a later one.
            EXPECT(tick <= dropped * 11 + roundTrip);
        }

    // The answer to an earlier look is not the answer to this one, across the wrap too.
    Request r;
    for (int look = 0; look < 600; ++look)
    {
        const std::uint8_t earlier = r.number;
        r.send(false);
        r.answer(earlier);
        EXPECT(r.waiting);
        r.answer(r.number);
        EXPECT(!r.waiting);
    }
}

int main()
{
    clamps();
    steering();
    pointingAt();
    easing();
    posing();
    answers();
    if (failures)
    {
        std::fprintf(stderr, "%d gaze checks failed\n", failures);
        return 1;
    }
    std::printf("All gaze checks passed\n");
    return 0;
}
