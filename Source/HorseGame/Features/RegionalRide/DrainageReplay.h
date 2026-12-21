#pragma once

// Compare two snapshots of the same planet reach. Cell IDs remain in planet space; callers must
// project them into a region before drawing or modifying terrain. No art-test valley is assumed.
#include "Features/WorldBrowser/WorldBrowser.h"
#include <algorithm>
#include <string>
#include <vector>

namespace regionalride
{
struct DrainageReplay
{
    std::string error;
    std::vector<int> before, after, abandoned, newOutlet;
    bool beforeReachesSea = false, afterReachesSea = false;
    bool ok() const { return error.empty(); }
};

inline DrainageReplay compareDrainage(const planetground::Snapshot& before, const planetground::Snapshot& after, int source)
{
    DrainageReplay result;
    if (!before.world || !after.world || before.seed != after.seed || before.world->seed != before.seed || after.world->seed != after.seed ||
        before.world->step != before.step || after.world->step != after.step ||
        before.world->grid.points.size() != after.world->grid.points.size() || before.version != after.version || before.step >= after.step)
    {
        result.error = "snapshots must describe the same planet in time order";
        return result;
    }
    if (!worldbrowser::validCell(*before.world, source) || before.world->cells[size_t(source)].h <= 0 ||
        after.world->cells[size_t(source)].h <= 0)
    {
        result.error = "source must be land in both snapshots";
        return result;
    }
    result.before = worldbrowser::outletPath(*before.world, source);
    result.after = worldbrowser::outletPath(*after.world, source);
    auto valid = [](const planet::World& world, const std::vector<int>& path) {
        if (path.empty() || path.size() > size_t(world.size())) return false;
        std::vector<int> cells = path;
        std::sort(cells.begin(), cells.end());
        if (std::adjacent_find(cells.begin(), cells.end()) != cells.end()) return false;
        const auto& last = world.cells[size_t(path.back())];
        return last.h <= 0 || last.down < 0 || last.down == path.back();
    };
    if (!valid(*before.world, result.before) || !valid(*after.world, result.after))
    {
        result.error = "drainage route is cyclic or incomplete";
        return result;
    }
    result.beforeReachesSea = before.world->cells[size_t(result.before.back())].h <= 0;
    result.afterReachesSea = after.world->cells[size_t(result.after.back())].h <= 0;
    // Preserve upstream order and omit shared cells, including any later reconfluence.
    for (int cell : result.before)
        if (std::find(result.after.begin(), result.after.end(), cell) == result.after.end()) result.abandoned.push_back(cell);
    for (int cell : result.after)
        if (std::find(result.before.begin(), result.before.end(), cell) == result.before.end()) result.newOutlet.push_back(cell);
    return result;
}
} // namespace regionalride
