// Offline checks for the date grove. Run with Tools/DateGrove/build.sh.
#include "BellyDance.h"
#include "Dates.h"
#include "Palms.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>

using namespace dategrove;

static int failures = 0;
#define CHECK(cond)                                                                    \
    do                                                                                 \
        if (!(cond))                                                                   \
        {                                                                              \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                \
        }                                                                              \
    while (0)

static std::vector<Joint> restPose()
{
    std::vector<Joint> joints;
    std::ifstream in("Tools/DateGrove/rest-pose.txt");
    for (Joint j; in >> j.name >> j.parent >> j.at.x >> j.at.y >> j.at.z;)
        joints.push_back(j);
    return joints;
}

static bool says(const Ask& a, const char* part)
{
    const char* why = refusal(a);
    return why && std::strstr(why, part);
}

static void rules()
{
    Ask good;
    good.muzzleToTray = 40;
    CHECK(!refusal(good));
    Ask a = good;
    a.muzzleToTray = 56;
    CHECK(says(a, "reach"));
    a.muzzleToTray = std::nan("");
    CHECK(says(a, "reach"));
    a = good, a.grounded = false;
    CHECK(says(a, "Land"));
    a = good, a.speed = 153; // a walk
    CHECK(says(a, "Stand still"));
    a = good, a.busy = true;
    CHECK(says(a, "dance"));
    a = good, a.bunches = 0;
    CHECK(says(a, "empty"));
}

static void supply()
{
    Tray t;
    for (int i = 0; i < kFullTray; ++i)
        CHECK(t.take());
    CHECK(!t.take() && t.bunches == 0); // the horse that loses the race gets nothing
    t.grow(kRegrowSeconds - .1);
    CHECK(t.bunches == 0);
    t.grow(.2);
    CHECK(t.bunches == 1);
    t.grow(1e6);
    CHECK(t.bunches == kFullTray);
    t.grow(1), t.take();
    t.grow(kRegrowSeconds - .5); // a full tray saves up nothing
    CHECK(t.bunches == kFullTray - 1);
    // A horse the server lets eat is not at once treated as leaving.
    CHECK(kStandingSpeed + kSlackSpeed < kLeavingSpeed && kLeavingSpeed < 153);
}

static void timeline()
{
    CHECK(!momentAt(10, -1).busy);
    for (double eaten : {0., 3.17, 3.4, 3.9, 100.01, 86400.33})
    {
        const double start = danceStart(eaten), end = danceEnd(eaten);
        CHECK(start >= eaten + kEatSeconds - 1e-6 && start < eaten + kEatSeconds + kBeatSeconds + 1e-6);
        CHECK(std::abs(start / kBeatSeconds - std::round(start / kBeatSeconds)) < 1e-6);
        CHECK(std::abs(end - start - 8) < 1e-9);
        double deepest = 0, biggest = 0;
        Moment last = momentAt(eaten, eaten);
        for (double t = 0; eaten + t < end; t += 1 / 240.)
        {
            const Moment m = momentAt(eaten + t, eaten);
            CHECK(m.busy);
            CHECK(m.bite >= 0 && m.bite <= 1 && m.dance >= 0 && m.dance <= 1);
            CHECK(m.bite == 0 || m.dance == 0);
            // Nothing jumps from one frame to the next.
            CHECK(std::abs(m.bite - last.bite) < .05 && std::abs(m.dance - last.dance) < .05);
            deepest = std::max(deepest, m.bite), biggest = std::max(biggest, m.dance);
            last = m;
        }
        CHECK(deepest > .99 && biggest > .999);
        CHECK(last.dance < .01);
        CHECK(!momentAt(end, eaten).busy);
    }
    // Two horses that ate at different moments are on the same beat.
    CHECK(momentAt(20, 14.2).beat == momentAt(20, 16.9).beat);
}

struct Posed
{
    std::vector<Quat> turned;
    std::vector<Vec> at;
};

// Applies turns the way NaqeebAnim.cpp does: in order, after the parents have moved.
static Posed poseWith(const std::vector<Joint>& rest, const std::vector<BoneTurn>& turns)
{
    std::map<int, BoneTurn> by;
    int last = -1;
    for (const BoneTurn& t : turns)
    {
        CHECK(t.joint > last); // parents first
        last = t.joint;
        by[t.joint] = t;
    }
    Posed p{std::vector<Quat>(rest.size()), std::vector<Vec>(rest.size())};
    for (size_t i = 0; i < rest.size(); ++i)
    {
        const int up = rest[i].parent;
        const Quat parent = up < 0 ? Quat{} : p.turned[size_t(up)];
        p.at[i] = up < 0 ? rest[i].at : p.at[size_t(up)] + parent.turn(rest[i].at - rest[size_t(up)].at);
        p.turned[i] = parent;
        if (const auto t = by.find(int(i)); t != by.end())
        {
            p.at[i] = p.at[i] + t->second.shift;
            p.turned[i] = t->second.turn * parent;
        }
    }
    return p;
}

static double degrees(Quat q)
{
    return 2 * std::atan2(std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z), std::abs(q.w)) * 180 / 3.14159265358979;
}

static void dance()
{
    const std::vector<Joint> rest = restPose();
    CHECK(rest.size() == 36);
    Dancer d;
    CHECK(d.setup(rest));
    CHECK(d.pose(3, 0, 0, {}).empty()); // an idle horse is left alone
    auto cookedRest = rest;
    for (auto& joint : cookedRest)
        for (char& c : joint.name)
            c = char(std::tolower(static_cast<unsigned char>(c)));
    Dancer cooked;
    CHECK(cooked.setup(cookedRest));
    CHECK(!cooked.pose(3, 1, 0, {}).empty());
    auto find = [&](const char* name) {
        for (size_t i = 0; i < rest.size(); ++i)
            if (rest[i].name == name)
                return i;
        CHECK(!"joint");
        return size_t(0);
    };
    const size_t pelvis = find("Pelvis"), chest = find("Chest"), tail = find("Tail1");
    double slide = 0, tilt = 0, jerk = 0, bend = 0;
    double left = 0, right = 0, up = -99, down = 99, chestSway = 0, tailSwing = 0;
    double hipBy[4] = {};
    Posed before;
    constexpr double frame = 1 / 80.; // the slowest frame the game may show
    for (double amount : {.3, 1.})
        for (double t = 0; t < 8; t += frame)
        {
            const double beat = t / kBeatSeconds;
            const Posed p = poseWith(rest, d.pose(beat, amount, 0, {}));
            for (const char* side : {"L", "R"})
                for (const char* end : {"F_", "H_"})
                {
                    for (const char* part : {"Pastern_", "Hoof_"})
                    {
                        const size_t j = find((std::string(part) + end + side).c_str());
                        slide = std::max(slide, length(p.at[j] - rest[j].at));
                        tilt = std::max(tilt, degrees(p.turned[j]));
                    }
                    const size_t knee = find((std::string("Cannon_") + end + side).c_str());
                    bend = std::max(bend, degrees(p.turned[knee] * p.turned[size_t(rest[knee].parent)].inverse()));
                }
            for (size_t i = 0; i < rest.size(); ++i)
                if (const int parent = rest[i].parent; parent >= 0 && i != pelvis)
                    CHECK(std::abs(length(p.at[i] - p.at[size_t(parent)]) - length(rest[i].at - rest[size_t(parent)].at)) < .02);
            if (t > 0)
                for (size_t i = 0; i < rest.size(); ++i)
                    if (rest[i].name.rfind("Tail", 0) != 0)
                        jerk = std::max(jerk, length(p.at[i] - before.at[i]));
            before = p;
            const Vec hip = p.at[pelvis] - rest[pelvis].at;
            left = std::min(left, hip.y), right = std::max(right, hip.y);
            up = std::max(up, hip.z), down = std::min(down, hip.z);
            chestSway = std::max(chestSway, std::abs(p.at[chest].y));
            tailSwing = std::max(tailSwing, degrees(p.turned[tail] * p.turned[pelvis].inverse()));
            hipBy[int(beat / 4)] = std::max(hipBy[int(beat / 4)], degrees(p.turned[pelvis]));
        }
    std::printf("hooves slide %.3f cm and tilt %.3f deg, knees bend %.1f deg, fastest joint %.2f cm a frame\n", slide, tilt, bend, jerk);
    std::printf("hips sway %.1f..%.1f cm and %.1f..%.1f up, turn %.1f/%.1f/%.1f/%.1f deg by move; chest %.1f cm, tail %.1f deg\n",
                left, right, down, up, hipBy[0], hipBy[1], hipBy[2], hipBy[3], chestSway, tailSwing);
    CHECK(slide < .1 && tilt < .01);
    CHECK(bend < 30);
    CHECK(jerk < 3);
    CHECK(left < -11 && right > 11); // readable from the chase camera
    for (double h : hipBy)
        CHECK(h > 5);
    CHECK(tailSwing > 14);
    // The sixteen beats end where they began, so consecutive dances join.
    const Steps a = stepsAt(0), b = stepsAt(16), c = stepsAt(15.9999);
    CHECK(length(a.body - b.body) < 1e-6 && length(c.body - b.body) < .01);

    // A missing bone switches the dance off instead of posing half a horse.
    std::vector<Joint> broken = rest;
    broken[find("Gaskin_L")].name = "Lost";
    Dancer none;
    CHECK(!none.setup(broken) && none.pose(1, 1, 0, {}).empty());
}

static void bite()
{
    const std::vector<Joint> rest = restPose();
    Dancer d;
    CHECK(d.setup(rest));
    size_t head = 0;
    while (rest[head].name != "Head")
        ++head;
    double fold = 0;
    // From against the stand to the edge of the reach, and off to either side.
    for (double away : {186., 195., 205.})
        for (double side : {-40., -20., 0., 20., 40.})
        {
            if (std::hypot(away - kMuzzleAhead, side) > kReach)
                continue;
            const Vec rim = nearRim({-away, side, 0});
            const Posed p = poseWith(rest, d.pose(0, 0, 1, rim));
            const Vec lips = p.at[head] + p.turned[head].turn(Dancer::kMuzzle);
            const double miss = length(lips - rim);
            if (miss >= 6)
                std::printf("away %.0f side %.0f misses the dates by %.1f cm\n", away, side, miss);
            CHECK(miss < 6);
            CHECK(p.at[head].z > lips.z); // the face points down
            // Folding the shoulders any further bulges the chest.
            for (const char* name : {"Scapula_L", "Scapula_R"})
                for (size_t i = 0; i < rest.size(); ++i)
                    if (rest[i].name == name)
                        fold = std::max(fold, degrees(p.turned[i] * p.turned[size_t(rest[i].parent)].inverse()));
            for (size_t i = 0; i < rest.size(); ++i)
                if (rest[i].name.rfind("Hoof", 0) == 0)
                    CHECK(length(p.at[i] - rest[i].at) < .1);
        }
    std::printf("shoulders fold %.1f deg while eating\n", fold);
    CHECK(fold < 24);
}

static void grove()
{
    const Shape s = scenery();
    size_t triangles = s.size() / 3;
    CHECK(s.size() % 3 == 0);
    double lowestLeaf = 1e9;
    for (int i = 0; i < kFullTray; ++i)
    {
        const Shape b = bunch(i);
        triangles += b.size() / 3;
        for (const Corner& c : b)
        {
            CHECK(std::hypot(c.at.x, c.at.y) < kTrayRadius + 3);
            CHECK(c.at.z > kTrayHeight - 8 && c.at.z < kTrayHeight + 20);
        }
    }
    std::vector<Shape> all{s};
    for (int i = 0; i < kFullTray; ++i)
        all.push_back(bunch(i));
    for (const Shape& shape : all)
        for (size_t i = 0; i < shape.size(); i += 3)
        {
            const Vec a = shape[i].at, b = shape[i + 1].at, c = shape[i + 2].at;
            const Vec n = cross(c - a, b - a);
            CHECK(length(n) > .5); // no slivers
            CHECK(dot(unit(n), shape[i].normal) > .999);
            CHECK(std::abs(length(shape[i].normal) - 1) < 1e-6);
            // The ground faces up.
            if (a.z < 4 && b.z < 4 && c.z < 4)
                CHECK(shape[i].normal.z > .999);
        }
    for (const Corner& c : s)
        if (c.at.z > 100 && c.colour.g > c.colour.r)
            lowestLeaf = std::min(lowestLeaf, c.at.z);
    std::printf("%zu triangles, lowest leaf %.0f cm\n", triangles, lowestLeaf);
    CHECK(triangles < 6000);
    // The carpet's straight edges overlap the sand, so no grass shows between them, and the grass
    // that creeps back leaves the way in open.
    double sand = 1e9;
    for (const Corner& c : s)
    {
        if (std::abs(c.at.z - 2.5) < .01)
            sand = std::min(sand, std::hypot(c.at.x, c.at.y));
        if (c.at.z < 60 && c.colour.g > c.colour.r && c.colour.g > 2 * c.colour.b)
            CHECK(!(c.at.x < 0 && std::abs(c.at.y) < 300) && std::hypot(c.at.x, c.at.y) > kSandRadius - 20);
    }
    CHECK(sand < kCarpetRadius * .98);
    // The chase camera rides near 2.9 m.
    CHECK(lowestLeaf > 320);
    for (const Palm& p : kPalms)
    {
        // Dancers fit between the trunks and the tray, and the way in stays 4 m wide.
        CHECK(length(p.foot) > 330 + kTrunkRadius);
        CHECK(!(p.foot.x < 0 && std::abs(p.foot.y) < 400));
        // Clear of the valley's edge, 63 m along the trail.
        CHECK(p.foot.x < 400);
        for (const Palm& q : kPalms)
            CHECK(&p == &q || length(p.foot - q.foot) > 350);
    }
}

int main()
{
    rules();
    supply();
    timeline();
    dance();
    bite();
    grove();
    std::printf(failures ? "%d checks failed\n" : "all date grove checks passed\n", failures);
    return failures != 0;
}
