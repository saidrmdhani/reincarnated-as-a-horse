#include "Features/ConnectedCaves/CaveReconstruction.h"
#include <cassert>
#include <cmath>
#include <iostream>

int main()
{
    using namespace connectedcaves;
    auto ground = [](double, double) { return 100.0; };
    auto modeled = [](double, double, double depth) {
        Sample s;
        s.valid = true;
        s.hasPassage = true;
        s.ceilingDepth = 106;
        s.floorDepth = 134;
        s.depth = depth;
        s.inVoid = depth > 106 && depth < 134;
        s.saturated = depth >= 120 && depth < 126;
        s.discharge = s.saturated ? 0.5 : 0;
        return s;
    };
    CaveLayout layout;
    layout.x1 = 62000;
    assert(!reconstruct(layout, 0, 2000, 0, 1000, ground, modeled).ok());
    auto cave = reconstruct(layout, 0, 62000, -1000, 1000, ground, modeled);
    assert(cave.ok() && cave.hasWater && !cave.ceiling.empty() && !cave.water.empty());
    assert(reconstructedHeight(cave, 61000, 0, 100) == -11800);
    assert(reconstructedHeight(cave, 61000, 585, 100) == -12500);
    assert(reconstructedHeight(cave, 61000, 900, 100) == 100);
    for (size_t i = 1; i < cave.x.size(); ++i)
        assert(std::abs(cave.floor[i] - cave.floor[i - 1]) <= (cave.x[i] - cave.x[i - 1]) * .25);
    auto blocked = [](double, double, double) { return Sample{}; };
    assert(!reconstruct(layout, 0, 62000, -1000, 1000, ground, blocked).ok());
    auto steep = [](double x, double) { return x * .5; };
    assert(!reconstruct(layout, 0, 62000, -1000, 1000, steep, modeled).ok());
    auto dry = [modeled](double x, double y, double d) {
        auto s = modeled(x, y, d); s.discharge = 0; s.saturated = false; return s;
    };
    auto dryCave = reconstruct(layout, 0, 62000, -1000, 1000, ground, dry);
    assert(dryCave.ok() && !dryCave.hasWater && dryCave.water.empty());
    // The reconstruction must query the real karst model, not only authored samples.
    for (unsigned seed = 0; seed < 200; ++seed)
    {
        planet::World world(seed, 1, 0);
        int edge = -1;
        for (int i = 0; i < world.size(); ++i)
        {
            auto& cell = world.cells[static_cast<size_t>(i)];
            cell.sediment = 40; cell.magma = 0; cell.ground = 0.8; cell.underground = 0;
            if (edge < 0 && cell.down >= 0) edge = i;
        }
        assert(edge >= 0);
        auto& cell = world.cells[static_cast<size_t>(edge)];
        cell.underground = 0.5;
        const auto p = (world.grid.points[static_cast<size_t>(edge)] +
                        world.grid.points[static_cast<size_t>(cell.down)]).unit();
        const planet::V pole = std::abs(p.z) < 0.9 ? planet::V{0, 0, 1} : planet::V{0, 1, 0};
        const auto along = pole.cross(p).unit();
        const auto across = p.cross(along).unit();
        auto real = [&](double x, double y, double depth) {
            const auto point = (p + along * ((x - 61000) / 637100000.) + across * (y / 637100000.)).unit();
            return connectedcaves::sample(world, point, depth);
        };
        auto access = reconstruct(layout, 0, 62000, -1000, 1000, ground, real);
        assert(access.ok() && access.hasWater && !access.barriers.empty());
    }
    std::cout << "ConnectedCaves reconstruction: dimensions, grade, wet/dry, rejection and 200 modeled paths passed\n";
}
