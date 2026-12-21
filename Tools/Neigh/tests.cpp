// Offline checks for the neigh: rules, voice, breath and poses. Run with Tools/Neigh/build.sh.
#include "Breath.h"
#include "Call.h"
#include "Pose.h"
#include "Voice.h"
#include <cstdio>
#include <cstring>
#include <fstream>

using namespace neigh;

static int failures = 0;
#define CHECK(cond)                                                                       \
    do                                                                                    \
        if (!(cond))                                                                      \
        {                                                                                 \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    while (0)

static std::vector<Joint> restPose()
{
    std::vector<Joint> joints;
    std::ifstream in("Tools/DateGrove/rest-pose.txt");
    for (Joint j; in >> j.name >> j.parent >> j.at.x >> j.at.y >> j.at.z;)
        joints.push_back(j);
    return joints;
}

static bool says(const char* why, const char* part) { return why && std::strstr(why, part); }

static void rules()
{
    // Tap or hold.
    CHECK(strength(.1) == 0);
    CHECK(strength(std::nan("")) == 0);
    CHECK(strength(kTapSeconds) >= .2);
    CHECK(strength(kFullBreath) == 1 && strength(10) == 1);
    CHECK(strength(.6) < strength(.9));
    // A held call is longer, louder, carries further and leaves a bigger ring than a tap.
    for (double s : {.2, .6, 1.})
    {
        CHECK(length(s) > length(0));
        CHECK(loudness(s) > loudness(0));
        CHECK(reach(s) > reach(0));
        CHECK(ring(s) > 1.5 * ring(0));
        CHECK(puffs(s) > puffs(0));
        CHECK(puffs(s) <= 12);
    }
    CHECK(voicePitch(0) != voicePitch(1) && voicePitch(-1) == voicePitch(5));

    // Lungs: three quick calls, then a wait.
    Lungs lungs;
    for (int i = 0; i < kBreaths; ++i)
    {
        CHECK(!drawRefusal(10 + i * .5, lungs.at(10 + i * .5), 0, false));
        lungs.spend(10 + i * .5);
    }
    CHECK(says(drawRefusal(11.2, lungs.at(11.2), 0, false), "out of breath"));
    CHECK(!drawRefusal(11 + kBreathSeconds + .1, lungs.at(11 + kBreathSeconds + .1), 0, false));
    CHECK(lungs.at(1000) == kBreaths);
    CHECK(says(drawRefusal(5, 3, 5.2, false), "still calling"));
    CHECK(says(drawRefusal(5, 3, 0, true), "already"));

    // The server trusts a reported hold only as far as it could have happened.
    CHECK(heldOnServer(1, 1.2) == 1);
    CHECK(heldOnServer(2, .1) == .1 + kServerSlack);
    CHECK(heldOnServer(-1, 1) == 0 && heldOnServer(std::nan(""), 1) == 0);
    CHECK(heldOnServer(9, 9) == kLongestHold);
    CHECK(!stale(kLongestHold) && stale(kLongestHold + kServerSlack + .01));
}

static void interplay()
{
    Other a;
    a.id = 4, a.at = 10, a.length = length(1), a.pitch = voicePitch(0), a.reach = reach(1), a.distance = 600;
    // Nobody calling: a solo call at the horse's own pitch.
    Answer solo = answer(9, 1, .89, {a});
    CHECK(solo.kind == Kind::Solo && solo.partner == -1 && solo.pitch == .89 && solo.length == length(1));
    // A tap during the call cuts in.
    Answer cut = answer(10.5, 0, .89, {a});
    CHECK(cut.kind == Kind::Interrupt && cut.partner == 4 && cut.length == length(0));
    // A held release during the call joins it a fifth away and ends with it.
    Answer join = answer(10.5, .4, .89, {a});
    CHECK(join.kind == Kind::Harmony && join.partner == 4);
    CHECK(std::abs(join.pitch / a.pitch - 1.5) < 1e-9);
    CHECK(std::abs(10.5 + join.length - (a.at + a.length)) < 1e-9);
    // A high voice harmonises below.
    CHECK(std::abs(fifthFrom(1.12) - 1.12 * 2 / 3) < 1e-9);
    // Too far away, already over or already cut: nothing to answer.
    Other far = a;
    far.distance = a.reach + 1;
    CHECK(answer(10.5, 0, 1, {far}).kind == Kind::Solo);
    CHECK(answer(a.at + a.length + .01, 0, 1, {a}).kind == Kind::Solo);
    Other over = a;
    over.cutAt = 10.2;
    CHECK(answer(10.5, 0, 1, {over}).kind == Kind::Solo);
    // Near the end of a call, harmony still lasts long enough to see.
    CHECK(answer(a.at + a.length - .1, 1, 1, {a}).length >= .6);
    // The latest call wins.
    Other b = a;
    b.id = 7, b.at = 10.3;
    CHECK(answer(10.5, 0, 1, {a, b}).partner == 7);
    CHECK(answer(10.5, 0, 1, {b, a}).partner == 7);
}

static void lateJoin()
{
    // Each release voiced once, only after the peer began watching and only while fresh.
    CHECK(shouldVoice(true, 1, 0, .05));
    CHECK(!shouldVoice(false, 1, 0, .05));
    CHECK(!shouldVoice(true, 3, 3, .05));
    CHECK(!shouldVoice(true, 2, 3, .05));
    CHECK(!shouldVoice(true, 4, 3, kFreshSeconds + .01));
    CHECK(shouldVoice(true, 0, 65535, 0));
    CHECK(!shouldVoice(true, 65535, 0, 0));
}

static void voice()
{
    const auto tap = whinny(0, 1, length(0));
    const auto full = whinny(1, 1, length(1));
    CHECK(int(tap.size()) == int(length(0) * kSampleRate));
    CHECK(int(full.size()) == int(length(1) * kSampleRate));
    int16_t top = 0;
    for (int16_t v : full)
        top = std::max<int16_t>(top, int16_t(std::abs(int(v))));
    CHECK(top <= int16_t(kPeak * 32767) + 1);
    CHECK(top > int16_t(.8 * 32767));
    // Audible through the middle and silent at the ends.
    CHECK(rms(full, full.size() / 4, full.size() / 2) > .1);
    CHECK(tap.front() == 0 && tap.back() == 0);
    CHECK(whinny(1, 1, length(1), 13) != full);
    for (uint32_t seed : {7u, 13u})
        for (double strength : {0., .5, 1.})
        {
            const auto call = whinny(strength, .89, length(strength), seed);
            CHECK(rms(call) > .02);
            CHECK(call.front() == 0 && call.back() == 0);
        }
    CHECK(std::abs(full.front()) < 2000 && std::abs(full.back()) < 2000);
    // Pitch: count upward zero crossings in the loud part of two calls a fifth apart.
    auto crossings = [](const std::vector<int16_t>& w) {
        int n = 0;
        for (size_t i = w.size() / 8; i + 1 < w.size() / 3; ++i)
            n += w[i] < 0 && w[i + 1] >= 0;
        return n;
    };
    const auto low = whinny(.5, 1, 1.3), high = whinny(.5, 1.5, 1.3);
    const double ratio = double(crossings(high)) / crossings(low);
    CHECK(ratio > 1.3 && ratio < 1.7);
    // The breath is quieter than the call.
    const auto in = inhale(1.2);
    CHECK(rms(in) > .02 && rms(in) < rms(full));
    // Deterministic.
    CHECK(whinny(.3, 1, .9) == whinny(.3, 1, .9));
}

static void breath()
{
    Breath b;
    CHECK(!b.busy() && b.live() == 0 && b.ring() == 0);
    CHECK(int(b.shape({}).size()) == Breath::kCorners);
    const Vec muzzle{100, 0, 160}, forward{1, 0, 0};
    b.exhale(muzzle, forward, 0, puffs(0));
    b.ripple({0, 0, 0}, ring(0));
    b.step(.01);
    CHECK(b.live() >= 1 && b.ring() > 0);
    // Puffs stream forward out of the nostrils and the ring spreads.
    double r0 = b.ring();
    for (int i = 0; i < 20; ++i)
        b.step(1. / 60);
    CHECK(b.ring() > r0 && b.ring() <= ring(0));
    CHECK(b.live() == puffs(0));
    // Each puff in the shape sits ahead of the muzzle.
    const auto s = b.shape(muzzle);
    CHECK(int(s.size()) == Breath::kCorners);
    double ahead = 0;
    for (int i = 0; i < puffs(0) * Breath::kPuffCorners; ++i)
        ahead = std::max(ahead, s[size_t(i)].at.x);
    CHECK(ahead > muzzle.x + 30);
    // Everything ends and nothing is left to draw.
    for (int i = 0; i < 120; ++i)
        b.step(1. / 60);
    CHECK(!b.busy() && b.ring() == 0);

    // A cut call thins out at once.
    Breath c;
    c.exhale(muzzle, forward, 1, puffs(1));
    c.step(.05);
    const int before = c.live();
    c.cut();
    c.step(.2);
    CHECK(before >= 1 && c.live() == 0);
    // Wisps come in towards the nostrils and can be dropped.
    Breath w;
    w.wisp(muzzle, forward);
    const double start = length(w.shape(muzzle)[0].at - muzzle);
    w.step(.3);
    CHECK(length(w.shape(muzzle)[0].at - muzzle) < start);
    w.dropWisps();
    CHECK(!w.busy());
    // The ring faces up.
    Breath r;
    r.ripple({0, 0, 0}, 300);
    r.step(.1);
    const auto rs = r.shape({});
    CHECK(rs.back().normal.z > .99);
}

// The direction an ear opens after the turns, in component space.
static Vec earOpening(const std::vector<BoneTurn>& turns, const std::vector<Joint>& rest, int ear)
{
    // Compose turns down the parent chain, as NaqeebAnim does about component axes.
    std::vector<Quat> placed(rest.size());
    for (size_t i = 0; i < rest.size(); ++i)
    {
        Quat q = rest[i].parent >= 0 ? placed[size_t(rest[i].parent)] : Quat{};
        for (const BoneTurn& t : turns)
            if (t.joint == int(i))
                q = t.turn * q;
        placed[i] = q;
    }
    return placed[size_t(ear)].turn({-1, 0, 0});
}

static void poses()
{
    const auto rest = restPose();
    CHECK(rest.size() == 36);
    Body body;
    CHECK(body.setup(rest));
    Body broken;
    CHECK(!broken.setup({}));
    CHECK(broken.pose({.5, .1, 1, 1}).empty());
    // Quiet: no turns at all, so the slice drops out of the mesh.
    CHECK(body.pose({}).empty());
    int earL = -1, head = -1;
    for (size_t i = 0; i < rest.size(); ++i)
    {
        if (rest[i].name == "Ear_L")
            earL = int(i);
        if (rest[i].name == "Head")
            head = int(i);
    }
    auto turnOf = [](const std::vector<BoneTurn>& t, int joint) {
        for (const BoneTurn& b : t)
            if (b.joint == joint)
                return b.turn;
        return Quat{};
    };
    auto pitchOf = [](Quat q) { return std::asin(std::clamp(q.turn({-1, 0, 0}).z, -1., 1.)) * 180 / kPi; };
    // Drawing breath tucks the chin; calling tosses the muzzle up, more for a held call.
    Moment draw;
    draw.draw = 1;
    CHECK(pitchOf(turnOf(body.pose(draw), head)) < -5);
    Moment tap{0, .2, length(0), 0};
    Moment full{0, .5, length(1), 1};
    const double tapLift = pitchOf(turnOf(body.pose(tap), head)), fullLift = pitchOf(turnOf(body.pose(full), head));
    CHECK(tapLift > 3 && fullLift > tapLift + 5);
    // The head trembles at the trill while the call sounds and is still once it ends.
    double low = 1e9, high = -1e9;
    for (double t = .3; t < .9; t += .01)
    {
        const double v = Body::trill({0, t, length(1), 1});
        low = std::min(low, v), high = std::max(high, v);
    }
    CHECK(high - low > 4);
    CHECK(Body::trill({0, length(1) + .01, length(1), 1}) == 0);
    CHECK(body.pose({0, length(1) + .01, length(1), 1}).empty());
    // Cut short: ears flick back.
    Moment cut{0, .6, length(1), 1, .2};
    const Quat ear = turnOf(body.pose(cut), earL);
    CHECK(ear.turn({0, 0, 1}).x > .5);
    // Listening: the ears open towards the sound, wherever it is within their reach.
    for (double side : {-100., -60., -20., 0., 35., 90.})
    {
        const double a = side * kPi / 180;
        const Vec toSound{-std::cos(a), -std::sin(a), 0};
        CHECK(std::abs(bearing(toSound) - side) < 1e-6);
        Moment listen;
        listen.listen = 1;
        listen.bearing = bearing(toSound);
        const Vec open = earOpening(body.pose(listen), rest, earL);
        const double off = std::acos(std::clamp(dot(lowpoly::unit(open), toSound), -1., 1.)) * 180 / kPi;
        CHECK(off < 1);
    }
    // A sound directly behind turns the ears as far as they go.
    Moment behind;
    behind.listen = 1, behind.bearing = 180;
    const Vec open = earOpening(body.pose(behind), rest, earL);
    CHECK(std::abs(bearing(open) - 110) < 1);
}

int main()
{
    rules();
    interplay();
    lateJoin();
    voice();
    breath();
    poses();
    if (failures)
    {
        std::fprintf(stderr, "%d neigh checks failed\n", failures);
        return 1;
    }
    std::puts("neigh offline checks passed");
    return 0;
}
