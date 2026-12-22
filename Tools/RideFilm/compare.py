#!/usr/bin/env python3
"""Puts two films of the same ride side by side, at normal speed and then slowed down.

    Tools/RideFilm/compare.py before after            every scene both films hold
    Tools/RideFilm/compare.py before after stop ride  only these, in this order
    Tools/RideFilm/compare.py - after hare            one film alone

Labels name films in ValidationCaptures/Local/ride. Each scene plays once at 60 FPS, then the part in
SLOW again with every one of its 120 frames per second on screen, four times slower.
Writes <before>-<after>[-<scenes>].mp4 beside them.
"""
import csv
import subprocess
import sys
from pathlib import Path

FILMS = Path(__file__).resolve().parents[2] / "ValidationCaptures/Local/ride"
# The seconds worth a second look. Scenes that are not named here play once.
SLOW = {
    "stop": (3.2, 5.0),
    "hooves": (3.2, 4.8),
    "weave": (1.6, 3.6),
    "pivot": (4.3, 5.9),
    "meadow": (3.4, 5.4),
    "ford": (1.6, 3.4),
    "charge": (1.2, 2.8),
    "jump": (1.9, 3.7),
    "ride": (10.4, 12.2),
    "birds": (8.2, 10.0),
    "hare": (7.8, 9.6),
    "butterflies": (8.7, 10.4),
    "perch": (7.0, 9.0),
}
FONT = "fontsize=26:fontcolor=white:borderw=2:bordercolor=black@.55"


def scenes(label: str) -> dict[str, tuple[int, int]]:
    """First frame and one past the last frame of each scene."""
    found: dict[str, tuple[int, int]] = {}
    with open(FILMS / f"{label}.csv") as table:
        for row in csv.DictReader(table):
            frame = int(row["frame"])
            first, _ = found.get(row["scene"], (frame, frame))
            found[row["scene"]] = first, frame + 1
    return found


def main() -> None:
    before, after, *names = sys.argv[1:]
    films = [(name, label) for name, label in (("Before", before), ("After", after)) if label != "-"]
    held = [scenes(label) for _, label in films]
    names = names or [scene for scene in held[-1] if all(scene in film for film in held)]
    chain, reels = [], []
    clips = [(scene, slow) for scene in names for slow in (False, True) if not slow or scene in SLOW]
    for film in range(len(films)):
        chain.append(f"[{film}:v]split={len(clips)}" + "".join(f"[in{film}_{k}]" for k in range(len(clips))))
    for k, (scene, slow) in enumerate(clips):
        # On its last frame a scene has already sent the horse to the next one.
        length = min(film[scene][1] - film[scene][0] for film in held) - 2
        first, last = (int(t * 120) for t in SLOW[scene]) if slow else (0, length)
        for film, (title, _) in enumerate(films):
            start = held[film][scene][0]
            speed = "setpts=(PTS-STARTPTS)*4,fps=60" if slow else "setpts=PTS-STARTPTS,fps=60"
            text = f"{title}, quarter speed" if slow else title
            if len(films) == 1:
                text = "Quarter speed" if slow else ""
            note = f",drawtext=text='{text}':x=24:y=24:{FONT}" if text else ""
            chain.append(f"[in{film}_{k}]trim=start_frame={start + first}:end_frame={start + min(last, length)},{speed}{note}[f{film}_{k}]")
        inputs = "".join(f"[f{film}_{k}]" for film in range(len(films)))
        chain.append(f"{inputs}{f'hstack={len(films)}' if len(films) > 1 else 'null'}[c{k}]")
        reels.append(f"[c{k}]")
    chain.append(f"{''.join(reels)}concat=n={len(clips)}[out]")
    named = "-".join([label for _, label in films] + (sys.argv[3:] if len(sys.argv) > 3 else []))
    out = FILMS / f"{named}.mp4"
    subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-y", *[arg for _, label in films for arg in ("-i", str(FILMS / f"{label}.mp4"))],
                    "-filter_complex", ";".join(chain), "-map", "[out]", "-c:v", "libx264", "-preset", "medium", "-crf", "18",
                    "-pix_fmt", "yuv420p", "-movflags", "+faststart", str(out)], check=True)
    print(out)


if __name__ == "__main__":
    main()
