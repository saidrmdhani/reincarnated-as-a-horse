# Playtest HUD

The `PlaytestHud` feature is on by default for every client. It adds an FPS counter, a ping reading and a debug menu for multiplayer playtests. Everything is local to the player's own client and read-only. It sends no RPCs and changes no replicated state.

## Open and close the debug menu

- **F6** opens the menu during play. The horse stops, and the mouse cursor appears. The server and other players keep running.
- **F6** or **Escape** closes it. Riding controls and camera input return. F6 does nothing while the Trail Menu or the Rebirth Office is open.
- Inside the menu, **F** switches the FPS counter, **P** switches the ping reading and **X** hides both overlays. You can also use Up, Down, Enter or the mouse.

## What it shows

| Section | Readings |
| --- | --- |
| Performance | FPS and average frame time over the last half second, the frame cap (`t.MaxFPS`), game thread, render thread and GPU time |
| Network | Connection status, CLIENT or HOST role, player count, ping and the server address |
| Character | Local player name and id, position in metres, ground speed, gait, grounded or airborne, and Health and Happiness when a build has them (#94) |
| World and session | Map, field name, session time, enabled `PastureFeatures` and generator seeds (field, ground or planet) when they exist |

Unavailable readings appear dimmed with the reason, such as `NOT IN THIS BUILD`, `NO GENERATED WORLD`, `HOST` or `LOST`.

## Overlays

The FPS and ping chips sit in the top-right corner, away from the horse and the trail ahead. They move down while a new host's gate chip is showing. Each overlay can be switched on or off separately. Both remain visible after the menu closes, persist across travel and are saved in this machine's `GameUserSettings.ini` under `[PlaytestHud]`. The FPS value turns amber below the 80 FPS floor.

- **FPS** counts engine frames over half-second windows and refreshes every half second. With both overlays off, the refresh timer stops, so the feature has no per-frame cost.
- **Ping** shows the local player state's round-trip time (`APlayerState::GetPingInMilliseconds`), measured by this client's own connection to the server and averaged over about four seconds. The connection's latest average lag is used until the first value arrives. A host shows `HOST`, and an offline game shows `OFFLINE`. A closed connection shows `LOST` and clears the old value. A new connection starts fresh.

## Verification

```sh
./Tools/test-unit.sh HorseGame.PlaytestHud
./Tools/test-server.sh PlaytestFpsProbe    # two frame caps; only the changed client's counter moves
./Tools/test-server.sh PlaytestPingProbe   # 200 ms delay on one client; only its ping rises, then recovers
./Tools/test-server.sh PlaytestMenuProbe   # one horse gallops and jumps while the other stands; each menu reads its own
./Tools/PlaytestHud/review.sh              # rendered screenshots: overlays, menu and everything hidden
FEATURES=RailFixture,RailJumpProbe,PlaytestHudReview ./Tools/perf-check.sh   # 80 FPS floor with both overlays and the menu open
```

`PlaytestHudReview` is opt-in. It enables both overlays without saving them and opens the menu on a rendered client. With `-PlaytestHudShots`, it takes the review screenshots and exits.
