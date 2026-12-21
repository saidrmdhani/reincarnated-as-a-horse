// Offline tests for the MeadowReview preset. They plan the scene through review::plan, which calls
// genfield, biome::planArea and vista::farm exactly as the Unreal adapters do. Build and run with
// Tools/MeadowReview/build.sh.
#include "Features/MeadowReview/MeadowReview.h"
#include <cstdio>

namespace
{
int failures = 0;

void check(bool ok, const char* what)
{
    if (!ok)
    {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

void report(const std::vector<std::string>& problems, const char* what)
{
    for (const std::string& p : problems)
        std::printf("  %s\n", p.c_str());
    check(problems.empty(), what);
}

bool insideCapsule(const genfield::Field& f, const biome::Override& o, double x, double y, double grow = 0)
{
    biome::Override wider = o;
    wider.halfWidth += grow;
    return biome::detail::toSegment(f, wider, x, y) < wider.halfWidth;
}

void testPresetIsValidAndRepeatable(const review::Scene& s)
{
    check(s.ok(), "the preset plans without error");
    check(genfield::validate(s.field).empty(), "the field layout is valid");
    check(biome::validate(s.recipe).empty(), "the recipe is valid");
    const review::Scene again = review::plan();
    check(again.solids == s.solids, "planning twice gives the same solids");
    bool batches = again.plans.size() == s.plans.size();
    for (size_t i = 0; batches && i < s.plans.size(); ++i)
        batches = again.plans[i].batches == s.plans[i].batches;
    check(batches, "planning twice gives the same instance batches");
    check(review::record(again) == review::record(s), "the record is identical");
    // Pinned so an unnoticed change to any slice it composes shows up here. When a change is meant,
    // bump review::kVersion and update the value.
    const uint64_t digest = biome::digest(s.solids, s.field.seed);
    if (digest != 0xd2980794178ebd07ull)
        std::printf("  solid digest is now %016llx\n", (unsigned long long)digest);
    check(digest == 0xd2980794178ebd07ull, "the reviewed solids match version 2");
    const genfield::Surface g = genfield::build(s.field, genfield::fixtureRegion(s.field));
    check(g.ok(), "the whole field builds in one region");
}

void testLayout(const review::Scene& s)
{
    const genfield::Layout& l = s.field.layout;
    const double w = l.patchesX * l.patchSize, d = l.patchesY * l.patchSize;
    check(w >= 8000 && d >= 8000, "the field is at least 80 m on each side");
    check(l.originX >= -vista::kArenaHalf + 100 && l.originY >= -vista::kArenaHalf + 100 && l.originX + w <= vista::kArenaHalf - 100 &&
              l.originY + d <= vista::kArenaHalf - 100,
          "the field stays inside the arena walls");
    check(vista::validatePlace(review::farmPlace(), s.field).empty(), "the farm fits the arena and keeps off the field, starts and rail");
    // The path swings through the centre and curves left toward the fence ahead of the starts.
    const double startX = review::starts()[0].x;
    double prev = review::pathY(s.field, startX + 1600);
    bool left = true;
    for (double x = startX + 1800; x <= l.originX + w; x += 200)
    {
        const double y = review::pathY(s.field, x);
        left = left && y <= prev + 1e-9;
        prev = y;
    }
    check(left, "ahead of the starts the path only curves left");
    double fenceLo = 1e300, fenceHi = -1e300, fenceX = 1e300;
    for (const vista::Footprint& fp : s.farm.footprints)
        if (fp.solid && fp.hx == vista::kFenceLength / 2 && std::abs(fp.yaw - 90) < 1e-9)
            fenceLo = std::min(fenceLo, fp.y - fp.hx), fenceHi = std::max(fenceHi, fp.y + fp.hx), fenceX = std::min(fenceX, fp.x);
    const double end = review::pathY(s.field, l.originX + w);
    check(end > fenceLo + 150 && end < fenceHi - 150, "the path's far end meets the paddock fence head on");
    check(fenceX - (l.originX + w) < 600, "the fence stands just beyond the field's far edge");
    // The hill rises on the right of the starts and runs out flat before the field edge.
    const review::Point top = review::hillTop(s.field);
    check(top.y > review::starts()[3].y + 500 && top.x > startX + 2000, "the hill stands ahead and to the right of the starts");
    check(genfield::surfaceHeight(s.field, top.x, top.y) > 380, "the hill is about 4 m high");
    const genfield::Sample runout = genfield::sample(s.field, top.x, top.y + l.hillRadius + 300);
    check(runout.nz > 0.99 && runout.path == 0, "clear flat runout beyond the hill on the right");
    // Rideable everywhere a horse is sent.
    double steepest = 1;
    for (double x = l.originX; x <= l.originX + w; x += 50)
        for (double y = l.originY; y <= l.originY + d; y += 50)
            steepest = std::min(steepest, genfield::sample(s.field, x, y).nz);
    std::printf("steepest smooth slope on the field: %.1f degrees\n", std::acos(steepest) * 180 / review::kPi);
    check(steepest > review::kWalkableNz, "no slope on the field is steeper than 40 degrees");
}

void testStartsLineupAndRoute(const review::Scene& s)
{
    report(review::checkStarts(s), "the four review starts and four spares are flat, off the path and clear of solids, the farm and each other");
    report(review::checkLineup(s), "the staged lineup is clear of solids and the farm, on walkable ground");
    const review::RouteReport r = review::checkRoute(s);
    report(r.problems, "the review route keeps clear of every solid and stays walkable");
    std::printf("route %.0f m, closest solid %.0f cm from its centre line, steepest %.1f degrees, top %.0f cm\n", r.length / 100, r.clearance,
                r.steepest, r.highest);
    check(r.clearance >= review::kRouteClearance - 1, "the route's clearings leave a full corridor");
    check(r.highest > 380, "the route crosses the crest");
    // The route visits the three review angles named in the issue.
    bool crest = false, reverse = false, pass = false;
    for (const review::Waypoint& w : review::route())
        crest |= std::string(w.name) == "Crest", reverse |= std::string(w.name) == "Reverse angle", pass |= std::string(w.name) == "Close pass";
    check(crest && reverse && pass, "the route has a crest, a reverse angle and a close pass");
    // The first start is the reference horse's pose.
    check(review::kReviewStarts == review::lineup().size(), "one review start per lineup horse");
    check(review::starts()[0].x == review::lineup()[0].x && review::starts()[0].y == review::lineup()[0].y, "the reference horse starts in place");
}

void testEdgesAndClearings(const review::Scene& s)
{
    const biome::Override& quiet = s.recipe.overrides[0];
    size_t inside = 0, trees = 0, rocks = 0;
    for (const biome::Solid& solid : s.solids)
    {
        inside += insideCapsule(s.field, quiet, solid.footprint.x, solid.footprint.y);
        trees += solid.layer == biome::Trees, rocks += solid.layer == biome::Rocks;
    }
    std::printf("solids at the edges: %zu trees, %zu rocks, %zu in all\n", trees, rocks, s.solids.size());
    check(inside == 0, "no solid stands in the quiet centre");
    check(trees >= 10 && rocks >= 10, "pine and rock groups stand around the edges");
    size_t grassInside = 0;
    for (const biome::PatchPlan& p : s.plans)
        for (const biome::Batch& b : p.batches)
            if (b.layer == biome::Grass)
                for (const biome::Placed& i : b.items)
                    grassInside += insideCapsule(s.field, quiet, i.x, i.y);
    check(grassInside > 1000, "the quiet centre keeps its grass");
    // A flower-density edit never moves a solid.
    biome::Recipe fewer = s.recipe;
    fewer.from.flowers = 0.2;
    std::vector<biome::Solid> again;
    for (const biome::PatchPlan& p : biome::planArea(s.field, fewer, {0, 0}, {s.field.layout.patchesX - 1, s.field.layout.patchesY - 1}))
        again.insert(again.end(), p.solids.begin(), p.solids.end());
    check(again == s.solids, "a flower-density edit leaves every solid in place");
}

void testFraming()
{
    const review::Camera chase;
    const review::Framing a = review::frame(chase);
    std::printf("chase camera: ears %.1f%%, lowest hoof %.1f%%, horse spans %.0f%%-%.0f%% across\n", 100 * a.ears, 100 * a.hoof, 100 * a.left,
                100 * a.right);
    check(a.ears < a.hoof && a.ears > 0 && a.hoof < 1, "the chase camera frames the whole horse");
    const review::Camera capture = review::captureCamera();
    const review::Framing b = review::frame(capture);
    std::printf("capture framing: arm %.1f cm, origin %.1f cm above the capsule centre, camera %.0f cm up; ears %.2f%%, lowest hoof %.2f%%\n",
                capture.arm, capture.offsetZ, review::cameraHeight(capture), 100 * b.ears, 100 * b.hoof);
    check(std::abs(b.ears - review::kEarsLine) < 0.005, "capture framing puts the ears on the 41% line");
    check(std::abs(b.hoof - review::kHoofLine) < 0.005, "capture framing puts the lowest hoof on the 96% line");
    check(capture.yaw == chase.yaw && capture.pitch == chase.pitch && capture.fov == chase.fov && capture.aspect == chase.aspect,
          "capture framing keeps the chase camera's yaw, pitch and field of view");
    check(review::cameraHeight(capture) > 150 && capture.arm > 250, "capture framing stays a chase view, above and behind the horse");
    check(b.left > 0.05 && b.right < 0.95, "the whole horse stays inside the frame's width");
}

void testComposition(const review::Scene& s)
{
    const review::View v = review::referenceView(s, review::captureCamera());
    const review::Composition c = review::composition(s, v);
    const char* names[] = {"naqeeb", "crown", "bandana", "sombrero"};
    for (int i = 0; i < 4; ++i)
        std::printf("  %-8s at %.0f%% across, %.0f%% down, %.0f m away\n", names[i], 100 * c.horses[i].across, 100 * c.horses[i].down,
                    c.horses[i].depth / 100);
    std::printf("  stable roof %.0f%% across, %.0f%% down; windmill hub %.0f%%, %.0f%%; hill top %.0f%%, %.0f%%\n", 100 * c.stable.across,
                100 * c.stable.down, 100 * c.windmill.across, 100 * c.windmill.down, 100 * c.hill.across, 100 * c.hill.down);
    std::printf("  flowers in the lower corners: %zu left, %zu right\n", c.cornerFlowers[0], c.cornerFlowers[1]);
    for (const review::Screen& h : c.horses)
        check(h.inFrame(), "every lineup horse is in the reference frame");
    check(c.horses[1].across < 0.45, "the crown is on the left");
    check(c.horses[3].across > 0.55, "the sombrero is on the right");
    check(c.horses[2].depth > 2 * std::max(c.horses[1].depth, c.horses[3].depth), "the bandana is in the distance");
    check(c.horses[2].down < c.horses[1].down && c.horses[2].down < c.horses[3].down, "the bandana sits higher in the frame, on the hill");
    check(c.stable.inFrame() && c.windmill.inFrame(), "the stable and the windmill are in the frame");
    check(c.stable.across < 0.5, "the farm is ahead on the left, where the path turns");
    check(c.hill.inFrame() && c.hill.across > 0.5, "the hill top is in the frame, on the right");
    check(c.cornerFlowers[0] > 0 && c.cornerFlowers[1] > 0, "flowers in both near corners");
    // The look-back: the sombrero's body faces back toward the camera.
    const review::Pose som = review::lineup()[3];
    const double toCamera = std::atan2(v.y - som.y, v.x - som.x) * 180 / review::kPi;
    double diff = std::fmod(std::abs(toCamera - som.yaw), 360.0);
    diff = std::min(diff, 360 - diff);
    check(diff < 30, "the sombrero's body turns back toward the camera");
}

void printViewCounts(const review::Scene& s)
{
    size_t totals[biome::LayerCount] = {};
    for (const biome::PatchPlan& p : s.plans)
        for (int l = 0; l < biome::LayerCount; ++l)
            totals[l] += p.count(biome::Layer(l));
    const review::ViewCounts c = review::countInView(s, review::referenceView(s, review::captureCamera()));
    std::printf("busiest view (reference capture): %zu instances, %zu solids, %zu farm pieces\n", c.total, c.solids, c.farmPieces);
    for (int l = 0; l < biome::LayerCount; ++l)
        std::printf("  %-10s %6zu in view of %6zu\n", biome::layerName(biome::Layer(l)), c.layers[l], totals[l]);
    check(c.total > 0 && c.total < 30000, "the busiest view draws under 30,000 instances");
}
} // namespace

int main()
{
    const review::Scene s = review::plan();
    if (!s.ok())
        return std::printf("FAIL: %s\n", s.error.c_str()), 1;
    testPresetIsValidAndRepeatable(s);
    testLayout(s);
    testStartsLineupAndRoute(s);
    testEdgesAndClearings(s);
    testFraming();
    testComposition(s);
    printViewCounts(s);
    if (failures)
        return std::printf("%d meadow review checks failed\n", failures), 1;
    std::printf("meadow review tests passed\n");
    return 0;
}
