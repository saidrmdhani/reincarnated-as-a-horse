# Ground streaming

A bounded streaming experiment for P0 session 09 ([#72](https://github.com/fbal98/reincarnated-as-a-horse/issues/72)). Riders can ride beyond the first tiles, split up, turn back and find the same hill and boulders, without the whole course being loaded. The course is short on purpose. Full planetary travel and the valley route belong to [#27](https://github.com/fbal98/reincarnated-as-a-horse/issues/27) and [#33](https://github.com/fbal98/reincarnated-as-a-horse/issues/33).

> **Unverified in the engine.** This was written on a machine without Unreal. The offline tests below pass. The adapter, its probe, the automation tests, the session script and the 80 FPS check have not run, and no real streaming stall has been measured.

## Files

| File | Role |
| --- | --- |
| [`GroundStreaming.h`](../../Source/HorseGame/Features/GroundStreaming/GroundStreaming.h) | The engine-independent streamer: tile sets, jobs, stale results, footing, detail, edits and the apply budget. Plain C++20 on top of `Field.h`. |
| [`Course.h`](../../Source/HorseGame/Features/GroundStreaming/Course.h) | The course field, the server and client settings and the test edit. The game and the simulator use the same file. |
| [`GroundStreamingActor.cpp`](../../Source/HorseGame/Features/GroundStreaming/GroundStreamingActor.cpp) | The Unreal adapter: the `GroundStreaming` feature, background builds, pooled tile components and blockers. |
| [`GroundStreamingProbe.cpp`](../../Source/HorseGame/Features/GroundStreaming/GroundStreamingProbe.cpp) | Two riders ride the course out and back on a real server. |
| [`GroundStreamingTests.cpp`](../../Source/HorseGame/Features/GroundStreaming/GroundStreamingTests.cpp) | Engine automation tests through the shipped module. |
| `Scenario.h`, `tests.cpp`, `main.cpp` | The deterministic course simulation, its tests and a command-line runner. |
| `test-session.sh` | The networked session: slow load, test edit, late joiner, solids compared across four processes. |

## How it works

- **Tiles.** A tile is one generation-field patch, built with `genfield::build`. Neighbours share their edge bit for bit, in any build order. The tile size is `Layout::patchSize` (10 m on the course).
- **Sets.** Every update marks tiles as required (within `radius` of a rider's tile, or on its line of travel for `lookahead` seconds), retainable (within `radius + margin`) or neither. It returns the tiles requested, retained and retired.
- **Jobs.** Each tile has at most one job. Jobs start nearest first, with at most `maxJobs` running or waiting to apply. A tile that leaves the retain ring loses its job. A queued job is dropped and a running one is cancelled through a shared flag. Its result is refused.
- **Stale results.** Every job carries a generation token (seed, version, epoch) and the tile's edit revision. A result from an older generation or revision is refused and the tile builds again.
- **Footing.** Collision is replaced only when the new build is applied, in the same frame. A reseed or an edit therefore never removes the ground under a rider. Required tiles are never evicted. `blockers()` lists missing tiles next to riders, and the adapter fills each with an invisible box until its ground arrives, so a horse stops at the edge rather than falling.
- **Server and clients.** The server builds collision around every rider and no meshes. It looks one second further ahead than any client with the same radius, so its required tiles always contain a client's for the same riders, and it builds collision only, so it leads. A client therefore never has ground where the server still has a blocker, which would correct the horse. The simulator counts those ticks (`server behind a client`) and the tests require none at the normal delay. A client builds collision around every rider too, plus meshes at its own detail level (`-GroundDetail=0..2`). Collision is always the full lattice, so every peer has the same solids.
- **Detail without cracks.** Level 1 and level 2 meshes use 1 m and 2 m squares inside the tile. Every square on the tile's edge keeps all the 50 cm lattice points along that edge and fans from its centre. The edge is the same polyline at every level and matches the collision. The tests compare every edge segment.
- **Edits.** `EditRecord` stores removed prop ids per tile. A job takes a copy, so a removed boulder is never part of a build, even after eviction and return. The server replicates the list, so a late joiner receives it. Edits are in memory only. Persistent saves belong with the [planet journal](../Planet/README.md) and [#31](https://github.com/fbal98/reincarnated-as-a-horse/issues/31).
- **Budget.** `apply()` returns at most `applyPerTick` finished tiles. If a required tile arrives while the limit is full, a spare tile is retired first.

## The course

The course is a strip of 10 × 3 tiles along the arena's south side: X −5000 to 5000, Y −5000 to −2000. It keeps clear of the starts, the rail and the generation-field fixture. A pale path runs along it at about Y −3500. A low hill stands beside the path at (2500, −2650), and each tile has about four boulders. The test edit removes the boulder in tile (3, 2) nearest the riders' line onto the course.

On the route, both riders leave the starts. Rider 1 gallops east and rider 2 west. They meet in the middle, each rides to the end the other visited (evicted by then), and both return home. The simulator repeats this for `--cycles`. The default run includes a forced slow load from tick 120 to 480 (40 ticks per build instead of 3) and a late joiner at the first meeting.

## Chosen budget

| Setting | Value | Why |
| --- | --- | --- |
| `radius` / `margin` | 1 / 1 tile | A rider always stands with built ground 10 m ahead. The margin stops churn when riding along an edge. |
| `lookahead` | 1.5 s | At a gallop (772 cm/s) this requires the tile after the next one before the rider enters the next. |
| `maxResident` | 26 tiles | Two separated riders need at most 22. The course has 30, so eviction runs every lap. |
| `maxJobs` | 4 | Running plus finished-but-unapplied. Bounds memory to 4 tile builds in flight. |
| `lookahead` on the server | 2.5 s | One second more than clients, so the server's required set contains theirs. |
| `applyPerTick` | 1 per frame | One collision cook (800 triangles) and one mesh per frame. **The real cost of a cook is unmeasured.** |
| Apply budget | 8 ms per frame | `-GroundApplyBudgetMs=8`. After 5 s of warm-up, the slowest frame of tile applies must stay under it: the probe fails above it and `test-session.sh` fails on any `apply over budget` warning. 8 ms leaves 4.5 ms of an 80 FPS frame (12.5 ms) for everything else, so it catches a runaway cook, not the full frame budget; the rendered check measures that. |

The Unreal adapter also logs, every 2 s, resident tiles, jobs, collision bodies, blockers, the worst and peak apply time and **snaps**: jumps of the local horse over 50 cm that its velocity doesn't explain. Server corrections show up there; it's a heuristic, not the engine's own correction count.

Tile builds run at background priority. `-GroundSlowLoad` holds each finished result back for that many seconds instead of sleeping on a worker, so the forced stall never starves the engine's own tasks.

Each tile key has its own collision, mesh and boulder components, named after the key and net-addressable, so a horse standing on a streamed tile replicates it as its movement base. They're kept for the session (30 at most) and cleared while the tile is away. A boulder-only edit doesn't recook the tile's collision.

Offline, one tile build takes about 0.5 ms for collision plus a full-detail mesh, measured with g++ -O2 on this PC. Level 1 has 312 triangles and level 2 has 142, against 800 at full detail.

## Commands

```bash
Tools/GroundStreaming/build.sh                     # offline tests, plus two processes agreeing on the course digest
build/ground-streaming                             # one line per simulated second, then a summary
build/ground-streaming --slow 120 --cycles 4       # a harsher forced delay, more eviction cycles
build/ground-streaming --reseed 300                # a seed change in the middle of the slow load
build/ground-streaming edge                        # triangle counts per detail level

./Tools/test-server.sh GroundStreaming GroundStreamingProbe   # two riders, out and back
Tools/GroundStreaming/test-session.sh                          # slow load, test edit, late joiner, solids compared
```

Server and client flags: `-GroundSeed=73` (server), `-GroundDetail=0..2`, `-GroundApplyPerFrame=1`, `-GroundSlowLoad=0.4` (seconds added to each build), `-GroundTestEdit` (server), `-GroundReseedAfter=30` (server), `-GroundEditsFile=path` (server), `-GroundNoSave` (server) and `-GroundPoolLimit=96` (tile component sets kept before retired ones are destroyed).

Another feature can stream its own ground through this actor instead of the course: `UGroundStreamingFeature::SetSource` takes the field, a settings tweak and extra positions to keep streamed. [Globe entry](../GlobeEntry/README.md) uses it.

Default `build/ground-streaming` summary:

```
2115 ticks (70.5 s), held 207 ticks (6.9 s) at the edge of missing ground
server: max resident 26, evicted 98; all peers: max running+ready 4, max applied per tick 1, most tiles tracked 27
cancelled 0, refused cancelled 0, refused stale 0, stale applied 0, over budget 0
solids compared 420 (late joiner 93); edit 598bc2a1d812ad8c removed 1, tile evicted 2 times and rebuilt 2 times without it
server evictions per cycle: 48 50
```

The riders are held only during the forced slow load. At the normal delay nobody is held. With every build taking 150 ticks (5 s), riders are held for most of the route but are never without ground.

## Saved edits

The server keeps removed boulders across restarts. It loads the file at `BeginPlay`, before any tile builds, and saves after every accepted edit. Clients never read or write it; they get the edits by replication, as late joiners do.

- **Where:** `Saved/GroundStreaming-edits-SEED.txt` by default, or the path given by `-GroundEditsFile=`. `-GroundNoSave` turns loading and saving off; `test-session.sh` uses it so runs stay independent.
- **Not the Planet journal:** [`Saved/Planet-v2-SEED.txt`](../Planet/README.md) replays simulation steps and bridge builds. This file only lists removed props by stable id, so it has its own small format instead of reusing that one.
- **Format, version 1** (`streaming::saveEdits` / `streaming::loadEdits` in `GroundStreaming.h`; the values below are illustrative):

  ```
  GroundStreamingEdits 1
  seed 73
  version 1
  tile 3 2 1 598bc2a1d812ad8c
  end 9c1f0e7b2a4d6e10
  ```

  Each `tile` line holds the tile's x and y, the id count and each id in hex. `end` is the FNV-1a 64 of every byte before it. Tiles and ids are sorted, so the same edits always give the same bytes.
- **Safety:** the file is written to `.tmp` and moved over the old one. A file that is truncated, altered, from another seed or generation version, or in another format is refused whole: the server logs why, moves it to `.refused` and starts with no edits. It never loads only part of a file.
- **Restart check** (manual; it needs the engine):

  ```bash
  ./Tools/server.sh run -PastureFeatures=GroundStreaming -GroundTestEdit -GroundEditsFile=build/ground-edits.txt
  # wait for "GroundStreaming edits: saved 1", stop the server, then restart without the edit flag:
  ./Tools/server.sh run -PastureFeatures=GroundStreaming -GroundEditsFile=build/ground-edits.txt
  # expect "GroundStreaming edits: loaded 1"; a client joining with -PastureFeatures=GroundStreaming
  # logs the same "tile 3,2 solids" digest as the first run, without the test boulder.
  ```

  Offline, `savedEditsSurviveARestart` in `tests.cpp` covers the same path: save, write atomically, restart a new streamer, load, evict, return, with identical solids, plus refusal of truncated, altered and mismatched files.

## Use it from another feature

```cpp
#include "Features/GroundStreaming/GroundStreaming.h"

streaming::Config Config;          // or streamcourse::config(bIsServer, DetailBias)
Config.bounded = true;
Config.bounds = {0, 0, 10, 3};
streaming::Streamer Stream(Config, MyField); // any genfield::Field, including one with a PlanetGround source

// Every frame, on the game thread:
const streaming::Update Changes = Stream.update(Riders, LocalRiderId);
for (streaming::TileKey Key : Changes.retired) { /* remove the tile's components */ }
for (streaming::Job& Job : Stream.dispatch()) { /* run streaming::build(Job) on a worker, then Stream.complete(Result) */ }
for (const streaming::Apply& A : Stream.apply()) { /* A.retire, or swap A.build's collision and mesh in now */ }
for (streaming::TileKey Key : Stream.blockers(Riders)) { /* keep a solid volume over this missing tile */ }
```

The [adapter](../../Source/HorseGame/Features/GroundStreaming/GroundStreamingActor.cpp) is the full example.

## Checks still open

- **Not yet run:** the cold engine build, the automation tests, `test-server.sh GroundStreaming GroundStreamingProbe`, `test-session.sh` and the saved-edits restart check.
- **Not yet measured:** the rendered 80 FPS check with real streaming stalls. Record the worst 80-frame window, p99 and the longest frame. A synchronous collision cook in `Place` is the likely spike, so lower `-GroundApplyPerFrame` or move to async cooking with a handover if it fails.
- **Blockers:** they are invisible boxes that ignore the camera. A horse held at one simply stops. A visible cue, such as mist or a fence, is a later polish.
- **Boulders:** they use the engine cube as a placeholder, not low-poly art.
- **Forced slow load:** finished results are held back until a set time instead of sleeping on a worker. It is a test option only.
