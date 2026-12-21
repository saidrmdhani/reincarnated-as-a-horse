// CPU-only regression: c++ -std=c++20 -O2 -ffp-contract=off -Wall -Wextra
// -ISource/HorseGame -ISource/HorseGame/Features/Planet Tools/RegionalRide/tests.cpp -o build/regional-ride-tests
#include "Features/RegionalRide/DrainageReplay.h"
#include "Features/RegionalRide/DrainageScene.h"
#include "Features/GlobeEntry/GlobeEntryFord.h"
#include <cstdio>
#include <map>

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

static bool settle(streaming::Streamer& s, const std::vector<streaming::Rider>& riders, std::optional<uint32_t> viewer);

static void drainage()
{
    auto before = planetground::simulate(73, 4, 874);
    auto world = std::make_shared<planet::World>(*before.world);
    const size_t eventCount = world->events.size();
    world->tick();
    planetground::Snapshot after{world, 73, planetground::kSimulationVersion, world->step};
    const auto replay = regionalride::compareDrainage(before, after, 384);
    CHECK(replay.ok());
    CHECK(world->step == 875);
    CHECK(std::any_of(world->events.begin() + eventCount, world->events.end(), [](const planet::Event& e) {
        return e.step == 874 && e.cell == 1496 && std::string(e.kind) == "quake";
    }));
    CHECK(replay.beforeReachesSea);
    CHECK(!replay.afterReachesSea);
    CHECK(replay.before.size() > 2 && replay.after.size() > 1 && replay.after[1] == 1496);
    CHECK(replay.after.back() == 1496);
    CHECK(!replay.abandoned.empty() && !replay.newOutlet.empty());
    CHECK(std::find(replay.abandoned.begin(), replay.abandoned.end(), 1496) == replay.abandoned.end());
    CHECK(std::find(replay.newOutlet.begin(), replay.newOutlet.end(), 1496) != replay.newOutlet.end());
    CHECK(!regionalride::compareDrainage(after, before, 384).ok());
    CHECK(!regionalride::compareDrainage(before, after, -1).ok());
    const auto oldScene = regionalride::buildDrainageScene(before, after, {}, true);
    const auto newScene = regionalride::buildDrainageScene(before, after, {}, false);
    CHECK(oldScene.ok()); CHECK(newScene.ok());
    if (oldScene.ok() && newScene.ok())
    {
        CHECK(oldScene.ground->Active.size() == replay.before.size() - 1);
        CHECK(oldScene.ground->Abandoned.empty());
        CHECK(newScene.ground->Active.size() == replay.after.size() - 1);
        CHECK(!newScene.ground->Abandoned.empty());
        CHECK(newScene.ground->Active[0].from == 384 && newScene.ground->Active[0].to == 1496);
        const auto& old = newScene.ground->Abandoned[0];
        const double x = old.x0 * 0.25 + old.x1 * 0.75, y = old.y0 * 0.25 + old.y1 * 0.75;
        CHECK(!newScene.ground->water(x, y).wet);
        CHECK(oldScene.ground->water(x, y).wet);
        CHECK(newScene.ground->height(x, y) < newScene.region.ground->height(x, y) - 60);
        const auto& active = newScene.ground->Active[0];
        CHECK(newScene.ground->Abandoned.front().from == 384);
        const auto endpoint = globeentry::direction(newScene.region.basis, globeentry::cmPerRadian(newScene.region.settings), active.x1, active.y1);
        CHECK(endpoint.dot(after.world->grid.points[1496]) > 1 - 1e-12);
        const double ax = (active.x0 + active.x1) / 2, ay = (active.y0 + active.y1) / 2;
        CHECK(newScene.ground->water(ax, ay).wet);
        CHECK(newScene.ground->water(active.x1, active.y1 + 300).wet);
        CHECK(!oldScene.ground->water(active.x1, active.y1 + 300).wet);
        const auto sourceDirection = globeentry::direction(newScene.region.basis, globeentry::cmPerRadian(newScene.region.settings), ax, ay);
        CHECK(sourceDirection.dot(before.world->grid.points[384]) > 0);
        const auto repeatScene = regionalride::buildDrainageScene(before, after, {}, false);
        CHECK(repeatScene.ok() && repeatScene.digest == newScene.digest);
        const auto tile = genfield::patchAt(newScene.field, ax, ay);
        const auto sheet = stream::waterSheetOf(*newScene.ground, newScene.field.layout,
                                                genfield::patchRegion(newScene.field, tile.x, tile.y));
        const auto again = stream::waterSheetOf(*newScene.ground, newScene.field.layout,
                                                genfield::patchRegion(newScene.field, tile.x, tile.y));
        CHECK(!sheet.empty() && sheet.size() == again.size());
        for (size_t i = 0; i < sheet.size(); ++i)
            CHECK(sheet[i].x == again[i].x && sheet[i].y == again[i].y && sheet[i].z == again[i].z);
        streaming::Streamer replayStream(globeentry::streamConfig(true, 0), newScene.field);
        CHECK(settle(replayStream, {{1, ax, ay}}, {}));
        const auto* first = replayStream.tile({tile.x, tile.y});
        CHECK(first && first->hasCollision);
        const uint64_t checksum = first ? first->checksum : 0;
        CHECK(settle(replayStream, {{1, ax + 30000, ay}}, {}));
        CHECK(settle(replayStream, {{1, ax, ay}}, {}));
        const auto* returned = replayStream.tile({tile.x, tile.y});
        CHECK(returned && returned->hasCollision && returned->checksum == checksum);
        CHECK(replayStream.stats().evicted > 0);
        CHECK(oldScene.region.starts.size() == newScene.region.starts.size());
        for (size_t i = 0; i < oldScene.region.starts.size() && i < newScene.region.starts.size(); ++i)
            CHECK(oldScene.region.starts[i].x == newScene.region.starts[i].x && oldScene.region.starts[i].y == newScene.region.starts[i].y);
        for (const auto& start : newScene.region.starts)
            CHECK(newScene.ground->allowsSolid(start.x, start.y, globeentry::kFlatRadius));
    }
    std::printf("drainage: before %zu cells (%s), after %zu (%s), abandoned %zu, new %zu\n", replay.before.size(),
        replay.beforeReachesSea ? "sea" : "inland", replay.after.size(), replay.afterReachesSea ? "sea" : "inland",
        replay.abandoned.size(), replay.newOutlet.size());
}

static bool settle(streaming::Streamer& s, const std::vector<streaming::Rider>& riders, std::optional<uint32_t> viewer)
{
    for (int n = 0; n < 300; ++n)
    {
        s.update(riders, viewer);
        for (const auto& job : s.dispatch()) s.complete(streaming::build(job));
        s.apply();
        if (!s.stats().pending()) return true;
    }
    return false;
}

static void ride()
{
    globeentry::Settings settings;
    const auto snapshot = planetground::simulate(settings.seed, settings.depth, settings.step);
    const auto region = globeentry::chooseRegion(snapshot, settings);
    CHECK(region.ok());
    if (!region.ok()) return;
    const auto ford = globeentry::buildFord(region, false, 0);
    CHECK(ford.ground != nullptr);
    if (!ford.ground) return;
    const auto field = globeentry::fieldWithFord(region, ford.ground);
    streaming::Streamer server(globeentry::streamConfig(true, 0), field);
    streaming::Streamer client1(globeentry::streamConfig(false, 0), field);
    streaming::Streamer client2(globeentry::streamConfig(false, 0), field);
    CHECK(server.error().empty() && client1.error().empty() && client2.error().empty());
    std::map<streaming::TileKey, uint64_t> seen;
    size_t visits = 0, maxResident = 0;
    // Opposing riders traverse both ends, meet, and revisit the original end twice. Sampling
    // after settling exercises deterministic eviction/rebuild; this is not a physics simulation.
    for (int cycle = 0; cycle < 2; ++cycle)
        for (int leg = 0; leg < 2; ++leg)
            for (int step = 0; step <= 24; ++step)
            {
                const double t = double(step) / 24;
                const double x = (leg == 0 ? -1 : 1) * (6000 - 12000 * t);
                std::vector<streaming::Rider> riders{{1, x, -200}, {2, -x, 200}};
                CHECK(settle(server, riders, {}));
                CHECK(settle(client1, riders, 1u));
                CHECK(settle(client2, riders, 2u));
                for (const auto& rider : riders) CHECK(server.canStand(rider.x, rider.y));
                CHECK(client1.canStand(riders[0].x, riders[0].y));
                CHECK(client2.canStand(riders[1].x, riders[1].y));
                const auto stats = server.stats();
                maxResident = std::max(maxResident, stats.resident);
                CHECK(stats.resident <= std::max(server.config().maxResident, stats.required));
                for (const auto& [key, tile] : server.tiles())
                    if (tile.hasCollision)
                    {
                        CHECK(tile.collisionToken == server.token());
                        const auto [it, fresh] = seen.emplace(key, tile.checksum);
                        if (!fresh) { CHECK(it->second == tile.checksum); ++visits; }
                        const auto* a = client1.tile(key);
                        const auto* b = client2.tile(key);
                        if (a && a->hasCollision) CHECK(a->checksum == tile.checksum);
                        if (b && b->hasCollision) CHECK(b->checksum == tile.checksum);
                    }
            }
    CHECK(server.stats().evicted > 0 && visits > 0);
    CHECK(server.stats().pending() == 0 && client1.stats().pending() == 0 && client2.stats().pending() == 0);
    std::printf("regional ford: max resident %zu, evictions %llu, matching revisits %zu, final bodies %zu\n", maxResident,
        static_cast<unsigned long long>(server.stats().evicted), visits, server.stats().collisionBodies);
}

int main()
{
    drainage();
    ride();
    if (failures) std::fprintf(stderr, "%d checks failed\n", failures);
    else std::puts("regional ride offline checks passed");
    return failures ? 1 : 0;
}
