# Reincarnated as a Horse

An early Unreal Engine 5.9 game project featuring Naqeeb, a bay warmblood. The multiplayer arena uses the [rigged bay horse](Art/RideNaqeeb/Naqeeb-Bay.blend) with Naqeeb’s four gaits and jump. The standing pose is the rig’s rest pose. The cone remains a fallback if the horse assets are missing.

## Build with friends

Our next experiment is [Four Idiots and a Cart](docs/paddock/first-playable.md). Four horses share a hill, one cart, five bales and a seesaw. There is nothing to win. See the [ordered GitHub issues](docs/backlog.md), [playtest sheet](docs/paddock/playtest.md) and [planet art inventory](docs/planet-inventory.md). These describe planned work. The [standalone planet and opt-in globe](Tools/Planet/README.md), [Pine Valley](Tools/PineValley/README.md) and multiplayer arena can already be tried.

Start with [the daily workflow](docs/contributing.md). Read [why we play](docs/vision.md), see [what we want to try next](docs/roadmap.md), or pick a [world object, biome or mechanic](docs/world-slices.md) to build with your agent.

Use [Art/References](Art/References/README.md) for art direction. The [validation archive](ValidationCaptures/README.md) holds project previews and screenshots for checking changes only.

## Build and play on Windows

Install Unreal Engine 5.9, Visual Studio Build Tools with the C++ toolchain and a Windows SDK, and the .NET Framework 4.8.1 Developer Pack. Close the editor before building. From PowerShell at the repository root, run:

```powershell
.\Tools\windows.ps1 build
.\Tools\windows.ps1 play
```

If Unreal Engine 5.9 has no machine-wide registry entry, set `UE_ROOT` or pass `-EngineRoot` with the path to your trusted installation directory containing `Engine`. The `play` command opens standalone Pine Valley and accepts extra editor flags via `-UnrealArgs`. The multiplayer and verification commands below use Linux.

## Build and play on macOS

Install Unreal Engine 5.9 from the Epic Games Launcher and Xcode, then add Xcode's Metal shader compiler with `xcodebuild -downloadComponent MetalToolchain`. Close the editor before building. From the repository root, run:

```sh
./Tools/mac.sh build
./Tools/mac.sh play
```

Set `UE_ROOT` if Unreal Engine 5.9 is installed outside `/Users/Shared/Epic Games/UE_5.9`. `play` opens standalone Pine Valley. `host`, `join [HOST:PORT]` and `run` work like the `server.sh` commands below. The first launch can stay black for several minutes while macOS checks the engine libraries and Unreal compiles shaders. Run `./Tools/mac.sh progress` in another terminal to follow it. The verification commands below use Linux.

## Run local multiplayer

Use the Linux Unreal Engine 5.9 installation. Set `UE_ROOT` if the installation is outside `~/.local/opt/UnrealEngine-5.9.0`. From the repository root, build once and start the dedicated server.

```sh
./Tools/server.sh build
./Tools/server.sh run
```

Run `./Tools/server.sh join` in a separate terminal for each player. Move the mouse to turn. W and S move forward and backward, A and D sidestep, and Space jumps; hold Space for a little more height. Use 1–4 for walk, trot, canter and gallop. Hold Shift to gallop or Ctrl to walk, then release to return to the selected gait.

Hold Alt to look around without turning. Scroll to zoom and press F5 to cycle through chase, first person and front views. For the original camera and steering, choose Esc → Settings → Riding → Classic. In Classic, hold W to move, A or D to steer while moving, and S to brake.

For riding with a gamepad, use the left stick to move and the right stick to look. D-pad up and down change gait, the bottom face button jumps (tap twice for a spin jump), and clicking the right stick changes view. The menu button opens the trail menu; use the D-pad or left stick to navigate, bottom button to choose and right button to go back. Stick dead zone, look speed and vertical inversion are in Settings. In the Paddock, click the left stick to see the [controller guide](Tools/Paddock/README.md). Other feature controls may still require a keyboard and mouse.

Supported controllers vibrate on landings and successful Paddock kicks. Adjust controller vibration in Settings, including 0% to turn it off.

Settings → Paddock Keys lets you remap keyboard interactions in the Paddock. The riding and controller bindings are currently fixed.

The server runs through UnrealEditor in headless server mode and binds to loopback on UDP 7777. For a trusted LAN, set `BIND` to the host's LAN IP when starting the server and use `./Tools/server.sh join HOST_IP:7777` from another machine with the same build. Set `PORT` to change the port. Stop the server with Ctrl+C. Sessions are temporary and have no account authentication.

After building, run `./Tools/test-server.sh` for an isolated loopback test on UDP 17777. It starts a dedicated server and two headless clients, checks that each observes its peer galloping and jumping, and stops all three processes. Logs stay under `build/network-*`. Run `./Tools/test-unit.sh` for the automation tests.

To build a gameplay slice in parallel with friends, see [Build a slice](docs/slices.md). It covers feature folders, the shared rail fixture and per-slice tests such as `./Tools/test-server.sh RailFixture RailJumpProbe`.

## Play online

One friend hosts a ride and gets a six-character code. Friends type the code and ride along. Epic Online Services (EOS) connects players directly where it can and through Epic's relay otherwise, so nobody forwards a port. Joining by IP keeps working.

- **Set up once.** Save the six settings from the project owner in `.env.eos` at the repository root. See [the example](.env.eos.example). The menu, host and join scripts load them into a private, ignored Unreal profile. Keep both files out of Git. Remove `.env.eos` and `Config/Custom/HorseEOS/` to remove the local settings.
- **Host a ride.** Run `./Tools/TrailMenu/play.sh`, choose OPEN A FIELD, set the name and size, then choose OPEN THE GATE. Press I to see or copy the code.
- **Join a ride.** Choose JOIN FRIENDS and enter the six characters. The game signs in with a device ID. The host must stay in the game.
- **Play by IP.** With missing or incomplete settings the menu can still host and join by IP. `./Tools/server.sh host` also starts a listen server for IP connections.

Run `./Tools/test-unit.sh HorseGame.OnlinePlay` for codes, host options, travel addresses and messages, and `./Tools/test-server.sh --listen OnlinePlay ListenHostProbe` to check that a listen host and a client see each other gallop and jump. The probe runs over IP. A signed-in EOS ride needs two machines and is a manual check.

## Playtest HUD

Press F6 during play to open a read-only debug menu showing performance, network, character, and world and session readings. F6 or Escape closes it and returns riding controls. In the menu, F shows the FPS counter, P shows your ping to the server and X hides both. The counters remain in the top-right corner after the menu closes. See [Playtest HUD](Tools/PlaytestHud/README.md).

## Editor Hot Reload

With this project open in Unreal Editor, run `./Tools/server.sh reload` after a C++ implementation change. Look for **Reload/Re-instancing Complete** in the editor log. Restart Play In Editor to recreate characters after setup changes. The usual `build` command lets Unreal detect a running editor. For reflected type changes or standalone testing, close the project, run `./Tools/server.sh build-cold`, then restart the server and clients. Standalone sessions do not receive editor patches.

## Ride Naqeeb

Run `./Tools/test-unit.sh` for the riding properties. The tests compare two seconds of Unreal walking and steering against 240 FPS within 2 cm, exercise the camera and collision sweeps, and replay interrupted animation and feedback from 10 through 240 FPS with half-second stalls. The rail, network, and rendered checks are in [Verify the candidate](docs/contributing.md#verify-the-candidate).

The riding regressions also cover airborne steering, sliding down a wall, swept pivots, overhead beams, camera obstruction, a stalled launch and expiring buffered input. To replay the input and camera checks on two clients, run these commands separately.

```sh
./Tools/test-server.sh RidingStressProbe
PROBE_FPS=30 ./Tools/test-server.sh RidingStressProbe
MAP=/Game/Features/PineValley/PineTrail ./Tools/test-server.sh RidingStressProbe
```

In the arena the probe presses two gait keys together, switches gaits 20 times at 30 ms intervals, stalls the test clients for 180 ms during a gallop, then buffers a jump and boosts it. Both riders check the final camera against the horse, every tail cue, the spin and the return to rest. On PineTrail the probe rides the approach to the building and checks for a landing before turning away. Use the probe only in a test session. The deliberate stall is part of the arena check.

The default RideNaqeeb feature uses the assets in `Content/Features/RideNaqeeb`. Run `./Tools/test-unit.sh HorseGame.RideNaqeeb` to check the skeleton and clip durations and `./Tools/test-server.sh RideNaqeebProbe` to check peer playback.

Gaits crossfade over 0.3 s, and jumps over 0.12 s. Naqeeb leans into turns, follows the slope, stretches on takeoff and squashes on landing. The tail trails turns, lifts at speed and swishes once when the horse stops. Changing gait at rest flicks the tail. A jump pressed up to 150 ms before touchdown is buffered. The chase camera lags slightly, widens at a gallop and dips on landing. Settings → Reduced Motion disables camera lag, widening and landing dip. A warm Fresnel overlay brightens Naqeeb's sunlit edges. `Tools/RideNaqeeb/rim.py` creates it with the same editor command as the import below.

The playable [bay horse](Art/RideNaqeeb/Naqeeb-Bay.blend) uses the original 36-bone rig. The sculpt has a continuous body and legs, a shaped blaze, seven mane sections, a forelock and ten tail locks. The lit `BayPigment` material reads the mesh’s vertex colours. Six named material slots let the wardrobe change the coat, muzzle, markings and hair independently of the Classic model.

To replace just the mesh, close the editor and run these commands from the project root. The FBX files go into `build/naqeeb`. Omit `-NaqeebMeshOnly` to import the five clips too. The importer reuses `BayPigment` or creates it on first import.

```sh
blender -b Art/RideNaqeeb/Naqeeb-Bay.blend --python-exit-code 1 -P Tools/check_diorama.py -P Tools/RideNaqeeb/export.py
"${UE_ROOT:-$HOME/.local/opt/UnrealEngine-5.9.0}/Engine/Binaries/Linux/UnrealEditor-Cmd" \
  "$PWD/ReincarnatedAsAHorse.uproject" -run=pythonscript -script="$PWD/Tools/RideNaqeeb/import_naqeeb.py" \
  -NaqeebMeshOnly -AllowCommandletRendering -RenderOffscreen -unattended -nosound -ini:Engine:[ConsoleVariables]:Interchange.FeatureFlags.Import.FBX=False
```

To check the bay against the complete wardrobe, run these commands separately from the export. The Blender check samples the body at 120 Hz, checks hoof contact and tests all twelve accessories on every frame of the five clips.

```sh
./Tools/HorseStyles/build.sh
blender -b Art/RideNaqeeb/Naqeeb-Bay.blend --python-exit-code 1 -P Tools/check_diorama.py -P Tools/RideNaqeeb/check_bay.py
```

## Spin jump

Double-tap Space while moving. The first tap jumps as usual. A second tap within 0.3 s, while Naqeeb is still rising, lifts the jump to about 2 m, and Naqeeb's head spins once on the neck. Friends see the jump and the spin. A late tap, a tap after the top of the jump, a tap while standing still or a second boost gives an ordinary jump. The SpinJump feature is on by default and sets the head angle through RideNaqeeb's `HeadSpin`.

Run `./Tools/test-unit.sh HorseGame.SpinJump` for the rules and `./Tools/test-server.sh SpinJumpProbe` for a double tap, a late tap and a refused boost on the ground, seen from both clients.

## Look around

Hold the right mouse button and move the mouse to turn Naqeeb's head up to 70 degrees either side, 20 up or 30 down. The head turns first, the ears follow and the body keeps its course. Like Alt, the held button stops the mouse from steering, and the camera swings with the look. Release to ease home. Opening a menu or switching windows also lets go. Friends, including late joiners, see where you are looking. The HorseGaze feature is on by default. See [the gaze guide](Tools/HorseGaze/README.md) for the rules, the server API and the tests.

## Neigh

Tap N for a short call, or hold it to draw a breath and release a louder one. A tap during a friend's call cuts it short and a held call joins it in harmony. Friends see the breath, the head toss and a ring on the ground, and their own horse's ears turn to the caller, so calls read with the sound off. The Neigh feature is on by default. See [Neigh](Tools/Neigh/README.md) for the rules, the release event for the mouth interaction and the tests.

## Date grove

Four date palms stand at the far end of the Pine Valley trail, and to the riders' left in the arena. Start the server and every client with `-PastureFeatures=DateGrove`. Walk up to the tray, stand still and press T to eat a date. See [the grove's guide](Tools/DateGrove/README.md) for the rules and tests.

## Passerby

A tourist with a phone strolls beside the Pine Valley trail and ignores horses. Ride past one and your horse kicks. They sail over your head, land upside down in the ground ahead, get up and apologise. Wait for them and you get a pat. Good manners last for two encounters, then the phone comes out again.

![A horse kicks a tourist who ignored it, then gets a pat](ValidationCaptures/Passerby/passerby.gif)

The feature is opt-in. Pass `-PastureFeatures=Passerby` to the server and every client, or `-PastureFeatures=DateGrove,Passerby` for both. See [Passerby](Tools/Passerby/README.md) for the rules, code and tests.

## Health and happiness

Every horse has a Health and a Happiness meter, and each player sees their own in the bottom-left corner. For now they are display-only. Nothing changes them, and nothing reads them. The feature is on by default. See [Health and happiness](Tools/HorseMeters/README.md) for the rules and tests.

## Low-poly Naqeeb

Open [Naqeeb-Diorama.blend](Art/Naqeeb-Diorama.blend) in Blender 5.2 and press Space, or [watch the animation check](ValidationCaptures/Animation/Naqeeb-Diorama.mp4). The NLA timeline plays at 30 fps with cuts between actions. The jump follows the gallop once.

| Action | Frames | Frames per cycle |
| --- | --- | --- |
| Walk | 1–90 | 30 |
| Trot | 91–170 | 20 |
| Canter | 171–260 | 18 |
| Gallop | 261–350 | 15 |
| Jump | 351–385 | 35 |

The active camera shows the stride from the side. Select **Trail camera** in the Outliner and press Ctrl+Numpad 0 for the chase view. Both cameras follow the forward travel object.

With the Python dependencies below installed, run `./Tools/diorama.sh` to regenerate the low-poly scene from the packed animation scene and check the animation. This replaces `Art/Naqeeb-Diorama.blend`.

## Original Naqeeb animation previews

[Validation render of Naqeeb in the studio](ValidationCaptures/Animation/Naqeeb-Rigged.png)

[Watch the walk, trot, and gallop preview](ValidationCaptures/Animation/Naqeeb-Gaits.mp4)

### Explore the original animation

Open [Naqeeb-Gaits.blend](Art/Naqeeb-Gaits.blend) in Blender 5.2 LTS and press Space in the viewport. The scene contains a 36-bone rig and three repeating actions at 30 fps. The camera follows the horse as it moves forward.

| Action | Timeline frames | Frames per stride |
| --- | --- | --- |
| Walk | 1–90 | 30 |
| Trot | 91–170 | 20 |
| Gallop | 171–260 | 15 |

Use the NLA Editor to edit the gait strips. The **Forward travel • metres** object controls translation. The preview cuts between gaits. The rig uses forward kinematics, and extreme poses can distort the shoulders and hips.

## Open the engine project

Open [ReincarnatedAsAHorse.uproject](ReincarnatedAsAHorse.uproject) in Unreal Engine 5.9. The engine is installed separately. The project enables Epic's experimental Unreal MCP plugin.

## Rebuild Naqeeb

On Linux, put Blender 5.2 on PATH and run these commands from the repository root.

```sh
python3 -m venv .venv
source .venv/bin/activate
python -m pip install -r Tools/requirements.txt
./Tools/build.sh
```

The scripts use the AI-generated [source texture](Art/coat.png), construct the mesh and rig, solve the limb poses, and write build/Naqeeb-Gaits.blend. The last two steps report stride repeatability and hoof contact. The tracked scene stays unchanged. To replace it with the rebuilt copy, run `blender -b build/Naqeeb-Gaits.blend --python-exit-code 1 -P Tools/pack.py`.
