#include "Features/RegionalNavigation/RegionalNavigation.h"
#include "Features/PineCorridor/PineCorridor.h"
#include "Features/StreamBanks/StreamBanks.h"
#include <cstdio>
#include <cmath>

int main()
{
    globeentry::Settings settings;
    const auto snapshot = planetground::simulate(settings.seed, settings.depth, settings.step);
    const auto region = globeentry::chooseRegion(snapshot, settings);
    if (!region.ok()) { std::fprintf(stderr, "region refused: %s\n", region.error.c_str()); return 1; }
    const auto ford = globeentry::buildFord(region, false, 0);
    if (!ford.ground) { std::fprintf(stderr, "ford refused: %s\n", ford.error.c_str()); return 1; }
    const auto a = regionalnavigation::plan(region, ford.ground.get());
    const auto b = regionalnavigation::plan(region, ford.ground.get());
    if (!a.valid || !b.valid) { std::fprintf(stderr, "no landmark site on default region\n"); return 1; }
    if (a.mill.x != b.mill.x || a.mill.y != b.mill.y || a.mill.z != b.mill.z || a.board.x != b.board.x || a.board.y != b.board.y)
        { std::fprintf(stderr, "landmarks differ across identical planning\n"); return 1; }
    auto field = globeentry::fieldWithFord(region, ford.ground);
    if (!field.ground->allowsSolid(a.mill.x, a.mill.y, regionalnavigation::kMillRadius) ||
        !field.ground->allowsSolid(a.board.x, a.board.y, regionalnavigation::kBoardRadius) ||
        ford.ground->water(a.mill.x, a.mill.y).wet || ford.ground->water(a.board.x, a.board.y).wet)
        { std::fprintf(stderr, "landmark overlaps protected route or water\n"); return 1; }
    for (const auto& start : region.starts)
        if (std::hypot(start.x-a.mill.x,start.y-a.mill.y) < regionalnavigation::kMillRadius + globeentry::kFlatRadius + 200)
            { std::fprintf(stderr, "mill obstructs a start\n"); return 1; }
    auto layout = field.layout;
    layout.originX += 731; layout.originY -= 289;
    const auto overrides = regionalnavigation::reservations(a, layout);
    if (overrides.size() != 4 || overrides[0].u0 + layout.originX != a.mill.x ||
        overrides[0].v0 + layout.originY != a.mill.y || overrides[1].u0 + layout.originX != a.board.x ||
        overrides[2].groundCover || !overrides[2].solids || !overrides[2].understory)
        { std::fprintf(stderr, "landmark reservations use incorrect coordinates or classes\n"); return 1; }
    if (regionalnavigation::plan(region, nullptr).valid) { std::fprintf(stderr, "missing ford accepted\n"); return 1; }
    stream::Built composed = ford;
    composed.field = field;
    auto preset = banks::bankPreset();
    preset.keepOuts = {{a.mill.x, a.mill.y, regionalnavigation::kMillRadius + 100},
                       {a.board.x, a.board.y, regionalnavigation::kBoardRadius + 80}};
    const auto stones = banks::bankStones(composed, preset);
    if (!stones.error.empty()) { std::fprintf(stderr, "combined bank plan refused: %s\n", stones.error.c_str()); return 1; }
    biome::Recipe extra;
    extra.overrides = regionalnavigation::reservations(a, field.layout);
    extra = banks::reserveBanks(std::move(extra), field.layout, preset, stones);
    const auto recipe = corridor::regionalRecipe(field, *ford.ground, extra.overrides);
    if (!biome::validate(recipe).empty()) { std::fprintf(stderr, "combined corridor recipe refused\n"); return 1; }
    for (const genfield::PatchId tile : {genfield::PatchId{-1, -1}, genfield::PatchId{0, 0}})
        if (!corridor::planTile(field, recipe, tile).ok()) { std::fprintf(stderr, "combined corridor tile refused\n"); return 1; }
    std::printf("RegionalNavigation: mill (%.0f, %.0f), board (%.0f, %.0f), ford (%.0f, %.0f)\n", a.mill.x,a.mill.y,a.board.x,a.board.y,a.water.x,a.water.y);
    return 0;
}
