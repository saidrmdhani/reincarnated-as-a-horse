// Shape checks for George's yard: size, footing, fit in its block, outward faces and the two animated props.
#include "Features/George/FarmProps.h"
#include "horsetest.h"
#include <cstdio>

using namespace george;
using namespace george::props;
using namespace lowpoly;

namespace
{
constexpr double kPi = 3.14159265358979;

struct Box
{
    Vec lo{1e9, 1e9, 1e9}, hi{-1e9, -1e9, -1e9};
    void add(Vec v)
    {
        lo = {std::min(lo.x, v.x), std::min(lo.y, v.y), std::min(lo.z, v.z)};
        hi = {std::max(hi.x, v.x), std::max(hi.y, v.y), std::max(hi.z, v.z)};
    }
};
Box boundsOf(const Shape& s)
{
    Box b;
    for (const Corner& c : s)
        b.add(c.at);
    return b;
}
bool finite(const Shape& s)
{
    for (const Corner& c : s)
        if (!std::isfinite(c.at.x + c.at.y + c.at.z + c.normal.x + c.normal.y + c.normal.z))
            return false;
    return true;
}
Vec world(const Placed& p, Vec local) { return p.at + p.turn.turn(local * p.size); }
// Leaves are green, apples red and wood brown. The paint is graded but keeps its hue order.
bool isLeaf(const Corner& c) { return c.colour.g > c.colour.r && c.colour.g > c.colour.b; }
bool isRed(const Corner& c) { return c.colour.r > 2 * c.colour.g && c.colour.r > 2 * c.colour.b; }

struct Entry
{
    const char* name;
    Shape shape;
    size_t budget;
};
std::vector<Entry> all()
{
    return {{"hut", hut(), 700},       {"cot", cot(), 250},        {"trough", trough(), 250}, {"oats", oats(), 250},   {"tree", tree(), 700},
            {"crate", crate(), 250},   {"fence", fence(), 250},    {"rail", rail(), 250},     {"stump", stump(), 250}, {"apple1", prop(Apple1), 250},
            {"apple2", prop(Apple2), 250}, {"apple3", prop(Apple3), 250}, {"bucket", prop(Bucket), 250}, {"toolbox", prop(Toolbox), 250}};
}

// The winding number at p: 1 inside a closed shape with outward faces, 0 outside, summed over overlapping solids.
double winding(const Shape& s, Vec p)
{
    double total = 0;
    for (size_t i = 0; i + 2 < s.size(); i += 3)
    {
        // Faces are wound so that cross(c - a, b - a) points out; the formula wants the opposite order.
        const Vec a = s[i].at - p, b = s[i + 2].at - p, c = s[i + 1].at - p;
        const double la = length(a), lb = length(b), lc = length(c);
        const double den = la * lb * lc + dot(a, b) * lc + dot(a, c) * lb + dot(b, c) * la;
        total += 2 * std::atan2(dot(a, cross(b, c)), den);
    }
    return total / (4 * kPi);
}

// Triangles above z0 that cover (x, y) seen from above.
int coversAbove(const Shape& s, double x, double y, double z0)
{
    int n = 0;
    for (size_t i = 0; i + 2 < s.size(); i += 3)
    {
        const Vec a = s[i].at, b = s[i + 1].at, c = s[i + 2].at;
        if (std::min({a.z, b.z, c.z}) <= z0)
            continue;
        const auto side = [&](Vec p, Vec q) { return (q.x - p.x) * (y - p.y) - (q.y - p.y) * (x - p.x); };
        const double d1 = side(a, b), d2 = side(b, c), d3 = side(c, a);
        if (!((d1 < 0 || d2 < 0 || d3 < 0) && (d1 > 0 || d2 > 0 || d3 > 0)) && (d1 != 0 || d2 != 0 || d3 != 0))
            ++n;
    }
    return n;
}
} // namespace

TEST(windingMeasuresASolid)
{
    // The check itself: a unit cube wound as the game winds it is 1 inside and 0 outside.
    Shape cube;
    const Vec c[8] = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}};
    const int f[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    for (const auto& q : f)
    {
        outward(cube, c[q[0]], c[q[1]], c[q[2]], {.5, .5, .5}, paint(0xffffff));
        outward(cube, c[q[0]], c[q[2]], c[q[3]], {.5, .5, .5}, paint(0xffffff));
    }
    CHECK_NEAR(winding(cube, {.5, .5, .5}), 1, 1e-6);
    CHECK_NEAR(winding(cube, {3, .5, .5}), 0, 1e-6);
}

TEST(everyShapeIsWellFormed)
{
    for (const Entry& e : all())
    {
        ht::note("%s: %zu corners", e.name, e.shape.size());
        CHECK(!e.shape.empty());
        CHECK(e.shape.size() % 3 == 0);
        CHECK(e.shape.size() / 3 <= e.budget);
        CHECK(finite(e.shape));
        for (size_t i = 0; i + 2 < e.shape.size(); i += 3)
        {
            const Vec a = e.shape[i].at, b = e.shape[i + 1].at, c = e.shape[i + 2].at;
            const Vec n = cross(c - a, b - a);
            CHECK(length(n) > 1e-6);
            // The stored normal is the face's own normal, the same for all three corners.
            CHECK(dot(unit(n), e.shape[i].normal) > .999);
            CHECK(dot(e.shape[i].normal, e.shape[i + 1].normal) > .999 && dot(e.shape[i].normal, e.shape[i + 2].normal) > .999);
        }
        ht::notes().clear();
    }
}

TEST(everyFaceLooksOutOfASolid)
{
    // Just inside any face is inside the shape. A face wound the wrong way leaves the point at 0 or less.
    for (const Entry& e : all())
    {
        int bad = 0;
        for (size_t i = 0; i + 2 < e.shape.size(); i += 3)
        {
            const Vec a = e.shape[i].at, b = e.shape[i + 1].at, c = e.shape[i + 2].at;
            const Vec in = (a + b + c) * (1. / 3) - e.shape[i].normal * .05;
            if (winding(e.shape, in) < .5)
            {
                if (!bad)
                    ht::note("%s: triangle %zu at (%.1f %.1f %.1f) faces into nothing", e.name, i / 3, in.x, in.y, in.z);
                ++bad;
            }
        }
        CHECK(bad == 0);
        ht::notes().clear();
    }
}

TEST(everythingStandsOnTheGround)
{
    for (const Entry& e : all())
    {
        const std::string n = e.name;
        if (n == "oats" || n == "rail" || n.rfind("apple", 0) == 0 || n == "bucket" || n == "toolbox")
            continue; // These sit on something, or hang from it.
        const double low = boundsOf(e.shape).lo.z;
        ht::note("%s lowest z %.2f", e.name, low);
        CHECK(low >= -3 && low <= 1);
        ht::notes().clear();
    }
}

TEST(shapesStayInTheirBlock)
{
    const Box hutBox = boundsOf(hut()), cotBox = boundsOf(cot()), troughBox = boundsOf(trough()), crateBox = boundsOf(crate());
    // The hut's roof overhangs. Below the roof it keeps to the walls and their footings.
    for (const Corner& c : hut())
        if (c.at.z < 175)
            CHECK(c.at.x >= -kHutHalfX - 7 && c.at.x <= kHutHalfX + 7 && std::abs(c.at.y) <= kHutHalfY + 8);
    CHECK(hutBox.hi.z >= kHutFront && hutBox.hi.z <= kHutFront + 15); // the roof is the top
    CHECK(hutBox.hi.x >= kHutHalfX && hutBox.lo.x <= -kHutHalfX && hutBox.hi.y >= kHutHalfY && hutBox.lo.y <= -kHutHalfY);
    CHECK(cotBox.lo.x >= -kCotHalfX && cotBox.hi.x <= kCotHalfX && cotBox.lo.y >= -kCotHalfY && cotBox.hi.y <= kCotHalfY);
    CHECK(cotBox.hi.x >= kCotHalfX - 3 && cotBox.hi.y >= kCotHalfY - 3);
    CHECK_NEAR(cotBox.hi.z, kCotTop, .01);
    CHECK(troughBox.lo.x >= -kTroughHalfX - .01 && troughBox.hi.x <= kTroughHalfX + .01);
    CHECK(troughBox.lo.y >= -kTroughHalfY - .01 && troughBox.hi.y <= kTroughHalfY + .01);
    CHECK(troughBox.hi.x >= kTroughHalfX - 2 && troughBox.hi.y >= kTroughHalfY - 2);
    CHECK_NEAR(troughBox.hi.z, kTroughTop, 1.5);
    CHECK(crateBox.lo.x >= -kCrateHalf - .01 && crateBox.hi.x <= kCrateHalf + .01 && crateBox.lo.y >= -kCrateHalf - .01 &&
          crateBox.hi.y <= kCrateHalf + .01);
    CHECK(crateBox.hi.x >= kCrateHalf - 1 && crateBox.hi.y >= kCrateHalf - 1);
    CHECK_NEAR(crateBox.hi.z, kCrateTop, .01);

    const Box fenceBox = boundsOf(fence());
    CHECK(fenceBox.lo.x >= -kBay - 9 && fenceBox.hi.x <= kBay + 9);
    CHECK(fenceBox.lo.y >= -kFenceHalfY && fenceBox.hi.y <= kFenceHalfY);
    CHECK(fenceBox.hi.x >= kBay + 6 && fenceBox.lo.x <= -kBay - 6);
    CHECK_NEAR(fenceBox.hi.z, kFenceTop, .01);
    double topEast = 0;
    for (const Corner& c : fence())
        if (c.at.x > 12 && c.at.x < kBay - 8)
            topEast = std::max(topEast, c.at.z);
    CHECK(topEast < 70); // the east bay has no top rail
    int topWest = 0;
    for (const Corner& c : fence())
        if (c.at.x < -3 && c.at.x > -kBay + 3 && c.at.z > 90 && c.at.z < 110)
            ++topWest;
    CHECK(topWest > 0); // the west bay has one

    // The trunk stays in its block below the forks.
    double trunk = 0, crown = 0;
    for (const Corner& c : tree())
    {
        if (c.at.z < 165)
            trunk = std::max(trunk, std::hypot(c.at.x, c.at.y));
        if (isLeaf(c))
            crown = std::max(crown, std::hypot(c.at.x, c.at.y));
    }
    CHECK(trunk <= kTrunk + .01 && trunk >= kTrunk - 2);
    CHECK(crown >= 145 && crown <= 190);

    // The stump with its pail: the log is its radius, the pail is east of it and within 40 cm.
    double log = 0, far = 0;
    for (const Corner& c : stump())
    {
        const double r = std::hypot(c.at.x, c.at.y);
        far = std::max(far, r);
        if (r <= kStumpRadius + .5 && c.at.x > -kStumpRadius - 1)
            log = std::max(log, r);
        if (r > kStumpRadius + .5)
            CHECK(c.at.x > 0);
    }
    CHECK(log >= kStumpRadius - 1.5 && far <= 40);
    CHECK_NEAR(boundsOf(stump()).hi.z, kStumpTop + 0, 6); // the pail's handle may stand a little higher
    double top = 0;
    for (const Corner& c : stump())
        if (std::hypot(c.at.x, c.at.y) < 20)
            top = std::max(top, c.at.z);
    CHECK_NEAR(top, kStumpTop, .01);
}

TEST(theTreeCrownClearsAHorse)
{
    int leaves = 0, apples = 0;
    for (const Corner& c : tree())
    {
        if (isLeaf(c))
        {
            ++leaves;
            CHECK(c.at.z >= kCrownLow);
        }
        if (isRed(c))
            ++apples;
    }
    CHECK(leaves > 100);
    CHECK(apples >= 36); // at least three apples in 12 triangles
}

TEST(propsFitTheirBox)
{
    for (int i = 0; i < kProps; ++i)
    {
        const Vec e = extent(i);
        const Box b = boundsOf(prop(i));
        ht::note("prop %d bounds x %.1f..%.1f y %.1f..%.1f z %.1f..%.1f", i, b.lo.x, b.hi.x, b.lo.y, b.hi.y, b.lo.z, b.hi.z);
        const double slack = .01;
        if (isApple(i))
        {
            // The stalk's leaf may stand a few cm above.
            for (const Corner& c : prop(i))
                CHECK(std::abs(c.at.x) <= e.x + slack && std::abs(c.at.y) <= e.y + slack && c.at.z >= -e.z - slack && c.at.z <= e.z + 4);
            CHECK(std::max(b.hi.x, -b.lo.x) >= e.x - 1.5); // it fills the box
            CHECK(b.lo.z <= -e.z + 2);
        }
        else if (i == Bucket)
        {
            for (const Corner& c : prop(i))
            {
                if (c.at.z <= e.z + slack)
                    CHECK(std::abs(c.at.x) <= e.x + slack && std::abs(c.at.y) <= e.y + slack && c.at.z >= -e.z - slack);
                else
                    CHECK(std::abs(c.at.x) <= e.x + slack); // the handle
            }
            CHECK(b.hi.z >= e.z + 11 && b.hi.z <= e.z + 17); // about 14 above the top
            CHECK(b.hi.x >= e.x - 1);
        }
        else
        {
            CHECK(b.lo.x >= -e.x - slack && b.hi.x <= e.x + slack && b.lo.y >= -e.y - slack && b.hi.y <= e.y + slack);
            CHECK(b.lo.z >= -e.z - slack && b.hi.z <= e.z + slack);
            CHECK(b.hi.x >= e.x - 1 && b.hi.y >= e.y - 1 && b.lo.z <= -e.z + 1 && b.hi.z >= e.z - 1);
        }
        ht::notes().clear();
    }
    // A bucket and a toolbox are told apart by outline: one is round, one is long.
    const Box bucket = boundsOf(prop(Bucket)), toolbox = boundsOf(prop(Toolbox));
    CHECK(bucket.hi.x - bucket.lo.x < 1.2 * (bucket.hi.y - bucket.lo.y));
    CHECK(toolbox.hi.x - toolbox.lo.x > 1.8 * (toolbox.hi.y - toolbox.lo.y));
}

TEST(theHutLeavesHisWayToTheCotClear)
{
    // A corridor as wide as he is from the doorstep to the cot's edge, as high as he stands.
    const double x0 = kDoorstep.at.x - kHut.x - 12, x1 = kCot.x - kCotHalfX - kHut.x, half = kGirth;
    for (size_t i = 0; i + 2 < hut().size(); i += 3)
    {
        Box t;
        for (int k = 0; k < 3; ++k)
            t.add(hut()[i + k].at);
        const bool across = t.hi.x > x0 && t.lo.x < x1 && t.hi.y > -half && t.lo.y < half && t.hi.z > 2 && t.lo.z < 190;
        if (across)
            ht::note("triangle %zu blocks the way: x %.0f..%.0f y %.0f..%.0f z %.0f..%.0f", i / 3, t.lo.x, t.hi.x, t.lo.y, t.hi.y, t.lo.z, t.hi.z);
        CHECK(!across);
        ht::notes().clear();
    }
    // The cot is set against the back wall: the hut's back wall is behind it.
    CHECK(kHut.x + kHutHalfX > kCot.x + kCotHalfX);
}

TEST(cratedApplesLieInsideTheCrate)
{
    const Shape c = crate();
    for (int a = Apple1; a <= Apple3; ++a)
    {
        const Vec at = crated(a) - kCrate, e = extent(a);
        ht::note("apple %d at %.0f %.0f %.0f", a, at.x, at.y, at.z);
        CHECK(at.x - e.x >= -kCrateHalf + 3 && at.x + e.x <= kCrateHalf - 3);
        CHECK(at.y - e.y >= -kCrateHalf + 3 && at.y + e.y <= kCrateHalf - 3);
        CHECK(at.z + e.z <= kCrateTop);
        // Its bottom rests on the floor: the crate's highest upward face inside is at about 10.
        CHECK(at.z - e.z >= 10 - .5 && at.z - e.z <= 10 + 2);
        // No part of the crate passes through the apple's middle.
        CHECK(winding(c, at) < .5);
        ht::notes().clear();
    }
    // Open on top, and the floor is at about 10.
    CHECK(coversAbove(c, 0, 0, 12) == 0);
    double floor = 0;
    for (size_t i = 0; i + 2 < c.size(); i += 3)
    {
        Box f;
        for (int k = 0; k < 3; ++k)
            f.add(c[i + k].at);
        if (c[i].normal.z > .99 && f.lo.x < 0 && f.hi.x > 0 && f.lo.y < 0 && f.hi.y > 0)
            floor = std::max(floor, f.hi.z);
    }
    CHECK_NEAR(floor, 10, 1);
}

TEST(theTroughIsHollowAndTheOatsFitInIt)
{
    const Shape t = trough();
    CHECK(coversAbove(t, 0, 0, 30) == 0);
    CHECK(coversAbove(t, 0, 90, 30) == 0);
    const Box b = boundsOf(oats());
    CHECK(b.lo.x >= -26 && b.hi.x <= 26 && b.lo.y >= -112 && b.hi.y <= 112);
    CHECK(b.hi.z < kTroughTop && b.hi.z > kTroughTop - 12); // full, but under the rim
    CHECK(b.lo.z >= detail::kOatsFloor - 1);
    // Every vertex of the full heap is inside the trough's hollow.
    for (const Corner& c : oats())
        CHECK(c.at.z <= 28 || winding(t, c.at) < .5); // the heap's base is sunk 0.5 cm into the floor
    // It grows from the floor and stays inside at every size.
    for (double k = .05; k <= 1; k += .05)
    {
        State s;
        s.fed = true;
        s.act = Act::Pour;
        s.since = 0;
        const double now = .8 + (seconds(Act::Pour) - .8) * k; // some time in the pour
        const Placed p = oatsAt(s, now);
        for (const Corner& c : oats())
        {
            const Vec w = world(p, c.at);
            CHECK(w.z >= detail::kOatsFloor - .01 && w.z <= kTroughTop && (w.z <= 28 || winding(t, w) < .5));
        }
    }
}

TEST(theOatsRiseWhileHePoursAndStay)
{
    State s;
    s.chore = Chore::Feed;
    s.act = Act::Pour;
    s.since = 10;
    s.fed = true;
    CHECK(!oatsAt(s, 10).shown || oatsAt(s, 10).size < 1e-3); // not before the bucket tips
    CHECK(!oatsAt(s, 10.5).shown || oatsAt(s, 10.5).size < 1e-3);
    CHECK(oatsAt(s, 11.2).shown);
    State empty = s;
    empty.fed = false;
    CHECK(!oatsAt(empty, 12).shown);
    CHECK(!oatsAt(State{}, 5).shown);

    double last = -1;
    for (double now = 10; now <= 13; now += 1. / 240)
    {
        const Placed p = oatsAt(s, now);
        const double size = p.shown ? p.size : 0;
        CHECK(size >= last - 1e-9);
        CHECK(size - std::max(last, 0.) < .02); // no jump
        last = size;
        if (p.shown)
            CHECK_NEAR(p.at.z, detail::kOatsFloor * (1 - p.size), 1e-6); // it grows from the floor
    }
    CHECK_NEAR(last, 1, 1e-9);
    // Into the next act and for a late joiner it stays full and in the same place.
    State next = s;
    next.act = Act::Walk;
    next.since = 13;
    const Placed a = oatsAt(s, 13), b = oatsAt(next, 13), late = oatsAt(s, 500);
    CHECK(a.shown && b.shown && late.shown);
    CHECK_NEAR(a.size, b.size, 1e-9);
    CHECK_NEAR(a.at.z, b.at.z, 1e-9);
    CHECK_NEAR(late.size, 1, 1e-9);
    CHECK_NEAR(b.size, 1, 1e-9);
    // News that arrives before this clock reaches it shows nothing yet.
    CHECK(!oatsAt(s, 5).shown);
}

namespace
{
// Where the loose rail's two ends are, relative to its bay.
struct Ends
{
    Vec west, east;
};
Ends endsAt(const State& s, double now)
{
    const Placed p = railAt(s, now);
    return {world(p, {-kBay / 2 + 2, 0, 0}), world(p, {kBay / 2 - 2, 0, 0})};
}
double jump(const Ends& a, const Ends& b) { return std::max(length(a.west - b.west), length(a.east - b.east)); }
} // namespace

TEST(theLooseRailHangsFromItsNail)
{
    State s;
    s.chore = Chore::Fence;
    s.act = Act::Look;
    const Ends e = endsAt(s, 1);
    ht::note("west %.1f %.1f %.1f east %.1f %.1f %.1f", e.west.x, e.west.y, e.west.z, e.east.x, e.east.y, e.east.z);
    CHECK(railAt(s, 1).shown);
    CHECK(e.west.z >= 92 && e.west.z <= 108);          // its -X end stays up at rail height
    CHECK(e.east.z <= 14 && e.east.z >= -2);          // its +X end rests near the ground
    CHECK(e.east.y < -10 && e.east.y > -45 && e.west.y > e.east.y); // leaning toward George's side, -Y
    CHECK(e.west.x < -100 && e.east.x > 100);          // the rail has not moved off its bay
    // Its lowest point is on the ground, not in it.
    const Placed p = railAt(s, 1);
    double low = 1e9;
    for (const Corner& c : rail())
        low = std::min(low, world(p, c.at).z);
    CHECK(low >= -4 && low <= 6);
    ht::notes().clear();
    // Mended it is where the fence's top rail is: level, centred, at about 100.
    State m = s;
    m.mended = true;
    const Placed up = railAt(m, 1);
    CHECK_NEAR(up.at.x, 0, 1e-9);
    CHECK_NEAR(up.at.y, 0, 1e-9);
    CHECK_NEAR(up.at.z, 100, 1e-9);
    CHECK_NEAR(length(up.turn.turn({1, 0, 0}) - Vec{1, 0, 0}), 0, 1e-9);
    // And it matches the west bay's top rail.
    double lo = 1e9, hi = -1e9;
    for (const Corner& c : fence())
        if (c.at.x < -3 && c.at.x > -kBay + 3 && c.at.z > 90 && c.at.z < 110)
            lo = std::min(lo, c.at.z), hi = std::max(hi, c.at.z);
    double rlo = 1e9, rhi = -1e9;
    for (const Corner& c : rail())
        rlo = std::min(rlo, world(up, c.at).z), rhi = std::max(rhi, world(up, c.at).z);
    CHECK_NEAR((lo + hi) / 2, (rlo + rhi) / 2, 3);
}

TEST(theRailIsLiftedOverTheFirstSecondAndHeldTillMended)
{
    State look;
    look.chore = Chore::Fence;
    look.act = Act::Look;
    look.since = 5;
    State hammer = look;
    hammer.act = Act::Hammer;
    hammer.since = 7;
    State after = hammer;
    after.act = Act::Eat;
    after.chore = Chore::Lunch;
    after.since = 7 + seconds(Act::Hammer);
    after.mended = true;

    const double step = 1. / 240;
    Ends last = endsAt(look, 6.5);
    double biggest = 0;
    const auto follow = [&](const State& s, double from, double to)
    {
        for (double now = from; now <= to + 1e-9; now += step)
        {
            const Ends e = endsAt(s, now);
            biggest = std::max(biggest, jump(last, e));
            last = e;
        }
    };
    follow(look, 6.5, 7);                                   // loose, still
    follow(hammer, 7, 7 + seconds(Act::Hammer));            // the lift, then held
    follow(after, 7 + seconds(Act::Hammer), 30);            // mended and on into the next act
    ht::note("largest step %.3f cm in 1/240 s", biggest);
    CHECK(biggest < 1.5);
    ht::notes().clear();

    // It is up by the end of 1.5 s and does not drift afterwards.
    const Ends up = endsAt(hammer, 7 + 1.5), later = endsAt(hammer, 7 + 5), loose = endsAt(look, 6.5);
    CHECK(jump(up, later) < 1e-9);
    CHECK_NEAR(up.west.z, 100, 1e-6);
    CHECK_NEAR(up.east.z, 100, 1e-6);
    CHECK(jump(endsAt(hammer, 7), loose) < 1e-9);          // it starts from where it hung
    // Halfway it is between, east end first rising from the ground.
    const Ends mid = endsAt(hammer, 7 + .75);
    CHECK(mid.east.z > loose.east.z + 20 && mid.east.z < 80);
    CHECK(std::abs(mid.west.z - 100) < 10);
    // Late joiners at any age of the Hammer act see the same rail, and a news item ahead of the clock shows it loose.
    CHECK(jump(endsAt(hammer, 7 + 3), endsAt(hammer, 7 + 6)) < 1e-9);
    CHECK(jump(endsAt(hammer, 3), loose) < 1e-9);
    // If Hammer is interrupted the rail simply falls back to hanging.
    State interrupted = look;
    interrupted.act = Act::Wait;
    CHECK(jump(endsAt(interrupted, 20), loose) < 1e-9);
}

HORSETEST_MAIN()
