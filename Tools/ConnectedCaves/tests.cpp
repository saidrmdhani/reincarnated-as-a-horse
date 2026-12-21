#include "Features/ConnectedCaves/ConnectedCaves.h"
#include "Features/PlanetGround/PlanetGround.h"
#include <cassert>
#include <cmath>
#include <iostream>

int main()
{
    using namespace connectedcaves;
    int withEdge = 0;
    for (unsigned seed = 0; seed < 200; ++seed)
    {
        planet::World world(seed, 1, 0);
        int edge = -1;
        for (int i = 0; i < world.size(); ++i)
        {
            auto& c = world.cells[static_cast<size_t>(i)];
            c.sediment = 40;
            c.magma = 0;
            c.ground = 0.8;
            c.underground = 0;
            if (edge < 0 && c.down >= 0)
                edge = i;
        }
        assert(edge >= 0);
        world.cells[static_cast<size_t>(edge)].underground = 0.5;
        const auto a = world.grid.points[static_cast<size_t>(edge)];
        const auto b = world.grid.points[static_cast<size_t>(world.cells[static_cast<size_t>(edge)].down)];
        for (int k = 0; k <= 32; ++k)
        {
            const auto p = (a * (32 - k) + b * k).unit();
            auto cave = connectedcaves::sample(world, p, CentreDepth - 1);
            auto water = connectedcaves::sample(world, p, CentreDepth);
            assert(cave.inVoid && !cave.saturated && cave.discharge == 0);
            assert(water.inVoid && water.saturated && water.discharge > 0);
            assert(water.floorDepth > CentreDepth && water.ceilingDepth < CentreDepth);
            assert(sectionClear(water, 2, 6));
            assert(!sectionClear(water, 2, 0));
            assert(!sectionClear(cave, 2, 6));
        }
        // Split a chart through the flowing edge and compare its full shared boundary.
        const auto midpoint = (a + b).unit();
        const auto anchor = planetground::surfaceOf(midpoint);
        constexpr int scale = 8192;
        const int bx = std::clamp(static_cast<int>(std::lround((anchor.u + 1) * scale / 2)), 8, scale - 8);
        const int by = std::clamp(static_cast<int>(std::lround((anchor.v + 1) * scale / 2)), 4, scale - 4);
        auto wetLeft = section(world, anchor.face, bx - 8, by - 4, 8, scale, 120);
        auto wetRight = section(world, anchor.face, bx, by - 4, 8, scale, 120);
        assert(wetLeft[4 * 9 + 8].discharge > 0);
        for (int j = 0; j <= 8; ++j)
            assert(wetLeft[static_cast<size_t>(j * 9 + 8)] == wetRight[static_cast<size_t>(j * 9)]);
        auto aquifer = connectedcaves::sample(world, a, 95);
        assert(aquifer.valid && !aquifer.inVoid && aquifer.saturated && aquifer.discharge == 0);
        auto wet = connectedcaves::sample(world, a, CentreDepth);
        world.cells[static_cast<size_t>(edge)].underground = 0;
        auto dry = connectedcaves::sample(world, a, CentreDepth);
        assert(wet.discharge > 0 && dry.discharge == 0);
        assert(sectionClear(dry, 2, 0));
        assert(!connectedcaves::sample(world, {0, 0, 0}, 120).valid);
        ++withEdge;
        // Exercise independently generated neighbouring regions and reverse generation order.
        auto left = section(world, 0, 8, 8, 8, 32, 120);
        auto right = section(world, 0, 16, 8, 8, 32, 120);
        auto rightAgain = section(world, 0, 16, 8, 8, 32, 120);
        auto leftAgain = section(world, 0, 8, 8, 8, 32, 120);
        assert(left == leftAgain && right == rightAgain);
        for (int j = 0; j <= 8; ++j)
            assert(left[static_cast<size_t>(j * 9 + 8)] == right[static_cast<size_t>(j * 9)]);
        assert(section(world, 0, 30, 0, 3, 32, 120).empty());
    }
    std::cout << "ConnectedCaves: " << withEdge << " seeded drainage paths and boundary checks passed\n";
}
