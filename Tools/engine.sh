# Source from the project root. Finds Unreal Engine 5.9 on Linux or a Mac. UE_ROOT overrides the default folder.
if (( BASH_VERSINFO[0] * 100 + BASH_VERSINFO[1] < 404 )); then
  echo "These scripts need bash 4.4 or later. On a Mac, run: brew install bash" >&2
  exit 2
fi
if [ "$(uname -s)" = Darwin ]; then
  platform=Mac
  engine="${UE_ROOT:-/Users/Shared/Epic Games/UE_5.9}/Engine"
  editor="$engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor"
  game_module=Binaries/Mac/libUnrealEditor-HorseGame.dylib
else
  platform=Linux
  engine="${UE_ROOT:-$HOME/.local/opt/UnrealEngine-5.9.0}/Engine"
  editor="$engine/Binaries/Linux/UnrealEditor"
  game_module=Binaries/Linux/libUnrealEditor-HorseGame.so
fi
editor_cmd="$engine/Binaries/$platform/UnrealEditor-Cmd"
