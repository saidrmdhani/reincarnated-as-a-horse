#!/usr/bin/env bash
# Live startup progress for a Mac game window (Tools/mac.sh progress): reads the Unreal log and shows the phase.
L="$HOME/Library/Logs/ReincarnatedAsAHorse/ReincarnatedAsAHorse.log"
start=$(date +%s)
while :; do
  pid=$(pgrep -f "MacOS/UnrealEditor .*ReincarnatedAsAHorse.uproject.* -game" | head -1)
  log=/dev/null
  if [ -n "$pid" ] && [ -f "$L" ]; then
    # Ignore the log of an earlier session: it must be created after this game process started.
    started=$(date -j -f "%a %b %d %T %Y" "$(ps -o lstart= -p "$pid")" +%s 2>/dev/null || echo 0)
    [ "$(stat -f %B "$L")" -ge $((started - 5)) ] && log=$L
  fi
  mods=$(grep -c "InternalLoadLibrary" "$log")
  workers=$(pgrep -f ShaderCompileWorker | wc -l | tr -d ' ')
  cpu=$( [ -n "$pid" ] && ps -o pcpu= -p "$pid" | tr -d ' ' )
  last=$(tail -1 "$log" | sed -E 's/^\[[^]]*\]\[[^]]*\]//' | cut -c1-90)
  if [ -z "$pid" ]; then phase="Game is not running"
  elif grep -q -E "RequestExit|Fatal error" "$log"; then phase="Stopped with an error (see $L)"
  elif grep -q "Load map complete /Game/" "$log"; then phase="READY - click the game window and ride (shaders may finish in the background)"
  elif [ "$log" = /dev/null ]; then phase="Starting: macOS is checking the engine libraries"
  elif grep -q "LoadMap: /Game/" "$log" || [ "$workers" -gt 0 ]; then phase="Compiling shaders and loading the map"
  else phase="Loading engine modules"; fi
  e=$(( $(date +%s) - start ))
  clear
  printf 'Reincarnated as a Horse - startup\n\n'
  printf '  Phase           : %s\n' "$phase"
  printf '  Modules loaded  : %s\n' "$mods"
  printf '  Shader workers  : %s\n' "$workers"
  printf '  Game CPU        : %s%%\n' "${cpu:-0}"
  printf '  Watching for    : %dm %02ds\n\n' $((e/60)) $((e%60))
  printf '  Last log line   : %s\n' "$last"
  case "$phase" in READY*|Stopped*|"Game is not running") break ;; esac
  sleep 2
done
