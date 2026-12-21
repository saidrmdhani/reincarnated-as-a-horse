#include "Features/Strata/CoreExposure.h"
#include <cstdio>
#include <cmath>

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

int main()
{
    planet::World world(75, 2);
    for (int i = 0; i < world.size(); ++i)
    {
        world.cells[i].sediment = 150;
        world.cells[i].ore = .8;
        world.cells[i].fossils = .6;
        world.cells[i].ground = .5;
    }
    // Build right first, then left; the complete common face must agree.
    const auto right = strata::core::cutFace(world, 0, 8, 3, 1, 0, 4, 32, 30, 10);
    const auto left = strata::core::cutFace(world, 0, 4, 3, 1, 0, 4, 32, 30, 10);
    CHECK(left.valid && right.valid);
    for (int z = 0; z < 30; ++z)
        CHECK(left.samples[4 * 30 + z] == right.samples[z]);
    const auto invalid = strata::core::cutFace(world, 6, 0, 0, 1, 0, 1, 32, 1, 1);
    CHECK(!invalid.valid && invalid.samples.empty());
    const auto invalidSpacing = strata::core::cutFace(world, 0, 0, 0, 1, 0, 1, 32, 1, NAN);
    CHECK(!invalidSpacing.valid);
    // Direct core and cut face share the exact sampled material and depth.
    const auto direction = planet::cube(0, 2.0 * 8 / 32 - 1, 2.0 * 3 / 32 - 1);
    const strata::core::Column core(world, direction);
    for (int z = 0; z < 30; ++z)
    {
        const auto cut = right.samples[z];
        const auto inspection = core.at(z * 10., true);
        CHECK(cut == inspection);
        CHECK(cut.material == planet::sample(world, direction, z * 10.));
        CHECK(cut.exposed == !cut.material.voidSpace);
        CHECK(!core.at(z * 10., false).exposed);
    }
    CHECK(core.at(0, true).material.fossils > 0); // Density only, no invented identity.
    const auto signs = strata::core::surfaceSigns(core.at(0, true), .8);
    CHECK(signs.fossil > 0 && signs.fossil <= .8);
    CHECK(strata::core::surfaceSigns(core.at(0, false), .8) == strata::core::SurfaceSigns{});
    CHECK(strata::core::surfaceSigns(core.at(0, true), .1) == strata::core::SurfaceSigns{});
    auto empty = core.at(0, true);
    empty.material.ore = empty.material.fossils = 0;
    CHECK(strata::core::surfaceSigns(empty, 1) == strata::core::SurfaceSigns{});
    empty.material.voidSpace = true;
    empty.material.ore = empty.material.fossils = 5;
    CHECK(strata::core::surfaceSigns(empty, 1) == strata::core::SurfaceSigns{});
    // Identical shared outcrops have identical positions independent of tile order.
    const auto marksRight = strata::core::outcropMarks(right.samples[0], .8, 100, 200, 5, 40, 30, 20, 15);
    const auto marksLeft = strata::core::outcropMarks(left.samples[4 * 30], .8, 100, 200, 5, 40, 30, 20, 15);
    CHECK(!marksRight.empty() && marksRight == marksLeft);
    CHECK(strata::core::outcropMarks(core.at(0, false), 1, 0, 0, 0, 10, 10, 10, 0).empty());
    CHECK(strata::core::outcropMarks(empty, 1, 0, 0, 0, 10, 10, 10, 0).empty());
    auto zero = core.at(0, true);
    zero.material.ore = zero.material.fossils = 0;
    CHECK(strata::core::outcropMarks(zero, 1, 0, 0, 0, 10, 10, 10, 0).empty());
    CHECK(strata::core::outcropMarks(core.at(0, true), .1, 0, 0, 0, 10, 10, 10, 0).empty());
    // A durable change to a saved snapshot is read by both views after rebuilding.
    for (auto& cell : world.cells) { cell.sediment = 300; cell.ore = 2; cell.fossils = 1.2; }
    const auto changed = strata::core::cutFace(world, 0, 8, 3, 0, 1, 4, 32, 30, 10);
    const strata::core::Column newCore(world, direction);
    CHECK(changed.samples[0] == newCore.at(0, true));
    CHECK(changed.samples[0].material.fossils != right.samples[0].material.fossils);
    std::printf("core exposure: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}
