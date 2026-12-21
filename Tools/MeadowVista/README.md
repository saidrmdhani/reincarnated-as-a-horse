# Meadow vista

Afternoon light, a distant snowy ridge and a farm landmark for the generation field (P0 session 06, [#69](https://github.com/fbal98/reincarnated-as-a-horse/issues/69)). A warm sun from the upper left catches Naqeeb's mane. Pale peaks and a darker pine ridge close the horizon, with a gap where the sun sets. A red-roofed stable, a split-rail paddock fence and an open-frame windmill stand ahead and to the left of the field, so the route home turns left toward a roofline.

**Validation previews** · [Art references](../../Art/References/README.md) are stored separately.

| Toward the sun | Away from the sun |
| --- | --- |
| [Toward the sun](../../ValidationCaptures/MeadowVista/vista-toward.jpg) | [Away from the sun](../../ValidationCaptures/MeadowVista/vista-away.jpg) |

*Blender renders of the layout at 16:00, made by `vista.py preview`, with a box for a horse. They are not engine screenshots. Blender's sun and sky only approximate the Unreal preset.*

## Files

| File | Role |
| --- | --- |
| [`Vista.h`](../../Source/HorseGame/Features/MeadowVista/Vista.h) | Plain C++20: the light preset, farm pieces and footprints, fan angle, placement check and backdrop triangles. |
| [`MeadowVistaActor.cpp`](../../Source/HorseGame/Features/MeadowVista/MeadowVistaActor.cpp) | The Unreal adapter: three independent opt-in features. |
| [`MeadowVistaProbe.cpp`](../../Source/HorseGame/Features/MeadowVista/MeadowVistaProbe.cpp) | Two riders hit the fence; fan, sun count and backdrop collision checks. |
| `vista.py` | Stable, fence segment, windmill tower and fan, adapted from Pine Valley's cabin and mill. It also renders previews. |
| `import_vista.py` | Imports the four FBX files into `/Game/Features/MeadowVista` with Pine Valley's `Paint`. |
| `tests.cpp`, `main.cpp` | Offline tests, and a layout writer for previews. |

## Three features, each usable alone

- **`MeadowLight`** applies `vista::afternoon(hour, wind)` on every peer except a dedicated server:
  - It drives the map's own directional light. In the arena that is the sun on the game state. It adds a sun only if none appears within two seconds, and it removes its own as soon as another sun shows up, so there is never a second sun.
  - It adds a sky atmosphere, a sky light captured once and height fog, but only where the map has none.
  - It adds an unbound post-process volume with bloom and locked exposure: the histogram's minimum and maximum are both `kExposureEV100`, with exposure bias pinned at 0. The volume and sky light are spawned deferred, so their priority and mobility apply before they register. The sky is captured again if the fallback sun spawns after the first capture.
- **`MeadowBackdrop`** builds about 1,000 triangles: two rings of varied snowy massifs and separate pine stands, all beyond the 100 m arena walls (the nearest vertex is 54 m along an axis). It has no collision and casts no shadows. Pine Valley is untouched.
- **`MeadowFarm`** is spawned by the server, which replicates only the placement and wind strength.
  - Every peer builds the same solid boxes; a dedicated server skips the visual pieces. Reachable solid parts get boxes from `Vista.h` footprints that match the visible edges: the stable walls, each 3 × 0.2 × 1.2 m fence segment and the four windmill legs up to 2.5 m. Nothing else has collision.
  - The fan turns from `GameState` server time, so a late joiner sees the same blade angle without transform traffic. The probe compares the angle with the server time the farm applied and logs both, so a session can check that every client logs the same angle for the same time.

Inputs:
- `-MeadowHour=13..18` (default 16);
- `-MeadowWind=0..1` and `-MeadowWindYaw=deg`, which drive the gusts, cloud drift and fan speed;
- `-FarmAt=X,Y,Yaw` (default `3800,-1500,0`).

The server refuses a `-FarmAt` that would overlap the field, the starts, the fixed rail or a wall, and falls back to the default placement.

## Use the light preset without the rest

```cpp
#include "Features/MeadowVista/Vista.h"

const vista::Light L = vista::afternoon(17.0, {/*heading*/ 35, /*strength*/ 0.4});
Sun->SetWorldRotation(FRotator(L.sunPitch, L.sunYaw, 0));
Sun->SetTemperature(L.kelvin);      // with SetUseTemperature(true)
Sun->SetIntensity(L.lux);
// L.skyIntensity, L.fogDensity, L.fogFalloff, L.bloom, L.exposureEV100, L.windYaw, L.gust, L.cloudDrift
```

Move the whole farm with one transform, and check the placement first:

```cpp
const vista::Place Paddock{-2600, 2800, 135};
if (vista::validatePlace(Paddock).empty())
    for (const vista::Footprint& F : vista::farm(Paddock).footprints)
        ; // F.solid ones are collision; all keep other placements clear
```

## Commands

Offline: tests, layout and previews. No engine is needed.

```sh
./Tools/MeadowVista/build.sh
./Tools/GenerationField/build.sh && build/generation-field obj build/field.obj
build/meadow-vista layout build/vista.txt --hour 16            # add --farm X Y YAW to move the farm
blender -b -P Tools/MeadowVista/vista.py -- preview build/field.obj build/vista.txt build/vista-toward.jpg toward
blender -b -P Tools/MeadowVista/vista.py -- preview build/field.obj build/vista.txt build/vista-away.jpg away
```

Import the farm pieces. Close the editor first.

```sh
blender -b --python-exit-code 1 -P Tools/MeadowVista/vista.py
"${UE_ROOT:-$HOME/.local/opt/UnrealEngine-5.9.0}/Engine/Binaries/Linux/UnrealEditor-Cmd" "$PWD/ReincarnatedAsAHorse.uproject" \
  -run=pythonscript -script="$PWD/Tools/MeadowVista/import_vista.py" -nullrhi -unattended -nosound \
  -ini:Engine:[ConsoleVariables]:Interchange.FeatureFlags.Import.FBX=False
```

Until the pieces are imported, the farm uses tinted engine shapes. The collision boxes are the same either way.

In the engine:

```sh
./Tools/test-unit.sh HorseGame.MeadowVista
./Tools/test-server.sh MeadowFarm MeadowLight MeadowBackdrop MeadowVistaProbe
./Tools/server.sh run -PastureFeatures=GenerationField,MeadowLight,MeadowBackdrop,MeadowFarm -MeadowHour=16
./Tools/server.sh join 127.0.0.1:7777 -PastureFeatures=GenerationField,MeadowLight,MeadowBackdrop,MeadowFarm -MeadowHour=16
```

Moving the farm and removing the backdrop is a second run with `-FarmAt=-2600,2800,135` and without `MeadowBackdrop`. For the [rendered gameplay check](../../docs/contributing.md#rendered-gameplay-check), use the generation field's capture commands with these three features on every process. Capture the sunniest view (toward the sun from the field) and the most shadowed one (beside the stable, facing away).

## Budget

| Part | Triangles | Draws | Ticks |
| --- | --- | --- | --- |
| Backdrop | about 1,100 | 1, no shadows | none |
| Farm, imported pieces | about 1,300 (stable 134 polygons, fence 24 each, tower 140, fan 174) | 10 | the fan pivot, one rotation per frame |
| Farm collision | 12 boxes | none | none |
| Light | none | one sun, one sky light captured once, fog, atmosphere and post-process | for 10 s while waiting for the arena sun |

The cost to watch is the sky atmosphere and height fog on a GTX 1080-class GPU.
