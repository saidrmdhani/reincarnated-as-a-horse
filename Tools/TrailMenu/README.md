# Trail menu

After the normal cold build, run `./Tools/TrailMenu/play.sh` from the repository root. The title offers RIDE ALONE, OPEN A FIELD, JOIN FRIENDS, REINCARNATE, SETTINGS and QUIT. Existing direct client launches skip the title.

Use the mouse or Up, Down, Left, Right and Enter. Escape goes back one page, and from the Escape menu resumes riding. Nothing pauses the game.

On a controller, the menu button opens the trail menu. Navigate the menu and Rebirth Office with the D-pad or left stick; use the bottom face button to select and the right face button to go back. In the office, the D-pad also selects a suggested name. Typing a custom name or address still needs a keyboard. Settings includes stick dead zone, look speed and vertical inversion.

## Shared fields

- **Open a field.** Form H-2 asks for the place (Pine Valley), a field name and room for 2 to 4 horses, host included. OPEN THE GATE reloads the place as a listen server with `?listen?MaxPlayers=N?FieldName=...`. The game session turns away riders past `MaxPlayers`. With online play registered (see below) the backend hosts instead.
- **Join friends.** One field takes a code such as `H7K 3QX` (six characters, never 0, O, 1 or I; case, spaces and dashes are ignored) or an IPv4 address with an optional port. Ctrl+V pastes. An invalid code or address returns focus to the text field, keeping the text so it can be corrected; the message clears when the value changes. RIDING OVER shows the connection's steps and CANCEL. A failure names its cause: field full, wrong paperwork (outdated client or server), nobody came (no answer within 20 seconds or a timeout) or, for a code without online play, "ONLINE PLAY NOT SET UP. USE AN ADDRESS."
- **In a field.** Escape opens RESUME, HERD, INVITE FRIENDS, REINCARNATE, SETTINGS, CONTROLS and LEAVE THE FIELD (guest) or CLOSE THE FIELD (host). Tab opens the herd and I opens the invite during play. The herd lists each rider's coat, name, YOU and HOST tags, past life and ping. The host can pick a horse and send it home after a confirmation; the game session kicks it and its rider's title says "THE HOST SENT YOU HOME." The invite shows the online code, or else the host's LAN address, with a copy action.
- **HUD.** A small herd count, short arrival and departure notices and, for 12 seconds after opening, the host's code or address.
- **Exits.** The title names why a rider came back: left, closed, sent home, the host closed the field or the connection dropped. After leaving or a drop, `[R] RIDE BACK` rejoins the same code or address.

The server spawns an always-relevant `ATrailField` that replicates the field name, the host and who was sent home. A host that closes the field marks it closing first, so guests see who closed it.

Not built yet: a reset vote, muting horse calls and call volume, the nearby LAN list and a gate open/shut option.

## Online play seam

`FieldRides.h` declares `FFieldRides`. An online-play backend fills in `IsConfigured`, `Host`, `Join`, `Leave`, `Code`, `Status`, `Busy` and `Failed` at startup and calls `Reset()` on shutdown. While nothing is registered the menu uses the IP listen server. The comments in the header give each function's contract.

## Verification

Run `./Tools/test-unit.sh HorseGame.TrailMenu` for address and code parsing, field options, failure and exit copy, and the seam.

The two-client probe joins a dedicated server, checks the field name and herd, sends one rider home through the game session and expects that rider back on the title with the right reason:

```sh
./Tools/test-server.sh TrailFieldProbe
```

Run `./Tools/TrailMenu/review.sh` to capture every page at 1600 x 900 under `ValidationCaptures/Local/TrailMenu`: the title with exit reasons, join, failures, riding over, settings and Form H-2, then a hosted field with two headless guests: the HUD, the host's Escape menu, herd, send home, invite, close, controls, the guest's Escape menu and leave page, a real send-home notice, the Rebirth Office, the title after closing, and an invalid join address ready to correct (`TrailJoinInvalid`).

To check keyboard input and travel by address, start a fresh loopback server in one terminal and run the probe from another.

```sh
PORT=19846 MAP=/Game/Features/PineValley/PineTrail ./Tools/server.sh run
./Tools/TrailMenu/play.sh -TrailMenuJoinProbe -stdout -FullStdOutLogOutput
```

Expect `TrailMenuJoinProbe PASS` after the client joins, opens Escape, leaves and returns to a title that offers RIDE BACK. Stop the test server after the run.

`python3 Tools/TrailMenu/gamepad-check.py` runs the rendered settings, key remapping, office, join and leave check with simulated navigation, including conflict rejection, reset confirmation and invalid-address correction from RIDE OVER. It writes settings to an isolated file under `build/trail-gamepad-*`.

Anton is distributed with its SIL Open Font License in Content/Features/TrailMenu. The source checkout loads the TTF directly.
