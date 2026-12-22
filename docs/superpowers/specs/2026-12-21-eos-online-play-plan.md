# Play online with Epic Online Services

**Plan, 21 December 2026.** One friend presses **Host** and gets a short code. The others press **Join**, type the code and ride together. Nobody forwards a port, installs a VPN or rents a server. Epic's P2P service connects the players directly where it can and through Epic's relay otherwise. It is free, with no usage fees.

The current paths stay. `./Tools/server.sh run` and joining by IP keep working for tests, the LAN and a dedicated server.

## What we checked

- The **engine** is the Unreal 5.9 install at `~/.local/opt/UnrealEngine-5.9.0`, checked in its source.
- **Epic's documentation** was read on 21 December 2026:
  - [Online Subsystem EOS plugin](https://dev.epicgames.com/documentation/en-us/unreal-engine/online-subsystem-eos-plugin-in-unreal-engine)
  - [Online Services in Unreal Engine](https://dev.epicgames.com/documentation/en-us/unreal-engine/online-services-in-unreal-engine)
  - [Enable and configure Online Services EOS](https://dev.epicgames.com/documentation/en-us/unreal-engine/enable-and-configure-online-services-eos-in-unreal-engine)
  - [Device ID login](https://dev.epicgames.com/docs/api-ref/functions/eos-connect-create-device-id)
  - [Connect reference](https://dev.epicgames.com/docs/game-services/connect/connect-reference)
  - [EOS-Getting-Started](https://github.com/EpicGames/EOS-Getting-Started/blob/main/OnlineSubsystemEOS/README.md), written for 5.8
  - [EOS SDK release notes](https://dev.epicgames.com/docs/epic-online-services/release-notes), latest 1.20.0.3, 17 November 2026
- **The project:** the `TrailMenu` join page, `Tools/server.sh` and `Config/DefaultEngine.ini`.

| Finding | Source | What it means for us |
|---|---|---|
| `SocketSubsystemEOS`, the EOS P2P net driver, allows only `Win64`, `Mac` and `Android`. A Linux editor binary still ships in the install. | `SocketSubsystemEOS.uplugin`, `Binaries/Linux/` | **Main risk.** The driver may not load on Linux. Phase 0 tests this first. |
| In 5.9, `NetDriverEOSBase` and `bIsUsingP2PSockets` are deprecated. P2P is always on. Use `/Script/SocketSubsystemEOS.NetDriverEOS`. | `NetDriverEOSBase.h`, `NetDriverEOS.h` | Epic's documentation pages still show the old names. Follow the engine source. |
| `RelayControl` reads `NoRelays`, `AllowRelays` or `ForceRelays` from `[SocketSubsystemEOS]`. | `SocketSubsystemEOS.cpp` | `ForceRelays` lets us test the relay on a single network. |
| The classic `OnlineSubsystemEOS` logs in only with AccountPortal, Developer, ExchangeCode, PersistentAuth or ExternalAuth. It has no device login. | `OnlineSubsystemEOS` source, plugin docs | Every friend would need an Epic account and a browser login. |
| `OnlineServicesEOSGS` (Online Services v2, **Beta**) logs in with a device ID through EOS Connect, with no Epic account. It has Lobbies and Sessions, and it ships a socket helper for `SocketSubsystemEOS`. | `AuthEOSGS.cpp`, `LobbiesEOSGS.cpp`, `SocketSubsystemEOSUtils_OnlineServicesEOSGS.cpp` | This is the preferred stack. The device ID has to be created once by calling `EOS_Connect_CreateDeviceId` directly. |
| Device ID works on Linux, macOS and Windows desktops. On desktops the ID is kept until the game deletes it. It can't be combined with Anti-Cheat. | EOS Connect reference | A friend keeps the same player identity between sessions. We don't use Anti-Cheat. |
| Credentials go in `[OnlineServices.EOS]`: `ProductId`, `SandboxId`, `DeploymentId`, `ClientId`, `ClientSecret`, `ClientEncryptionKey`. Epic says to keep them out of source control. | Online Services EOS docs | The repo is **public**. Pass them at launch from a gitignored `.env.eos`. |
| `TrailMenu` accepts only IPv4 digits, `.` and `:`, up to 21 characters, then calls `ClientTravel(Address)`. | `TrailMenu.cpp` | The join page needs a code mode. |

## Architecture

```
Host: TrailMenu "Host"
  -> OnlinePlay: Connect device-ID login -> create lobby (code attribute, 4 members)
  -> ServerTravel arena?listen        (GameNetDriver = NetDriverEOS, fallback IpNetDriver)

Friend: TrailMenu "Join" + code
  -> OnlinePlay: device-ID login -> find lobby by code -> join lobby
  -> ClientTravel EOS:<host ProductUserId>:GameNetDriver:<channel>
  -> EOS P2P: direct connection after NAT traversal, otherwise Epic relay
```

- The server stays in charge. Today it's a dedicated server. With EOS it becomes a **listen server**, where the host also rides.
- The lobby only lets friends find the host's ProductUserId. Game traffic still uses Unreal replication over `NetDriverEOS`.
- When a run has no credentials, or EOS fails, the game falls back to `IpNetDriver`, so probes and LAN play don't change.

## Phase 0: Prove it works on Linux (go/no-go, about 1 day)

Work on a throwaway branch with no gameplay changes.

1. **Developer Portal (owner):**
   - Create the product.
   - Create a client with the **Peer2Peer** policy.
   - Note the Product, Sandbox and Deployment IDs.
   - Accept Epic's developer terms. That's the owner's decision; contact Epic about the terms if anything is unclear.
2. **Secrets:**
   - Put the values in `.env.eos`. It's already gitignored by `.env*`.
   - Enter them through a secure prompt or on your own machine, never in chat.
3. **Load test:** enable `OnlineServicesEOSGS` and `SocketSubsystemEOS`, start `server.sh join` with `-game` and check the log for `SocketSubsystemEOS` and `NetDriverEOS`.
   - If it doesn't load, try options A to C below in order. Record the result before going further.
4. **Login test:** device-ID login. Create the ID, then Connect login with `ExternalLoginType::DeviceIdAccessToken` and `[OnlineServices.EOS.Auth.Login] EASAuthEnabled=false`, then log the ProductUserId.
   - Confirm the exact section name. The config prefix is `OnlineServices.EOS.<Interface>`.
5. **Connection test:**
   - Run a host and a client on **two different home networks**, once with `RelayControl=AllowRelays` and once with `ForceRelays`.
   - Record round-trip time on each.
   - Ride for 30 minutes to check idle timeouts.

**Options if `SocketSubsystemEOS` won't load on Linux:**
- **A.** Add `Linux` to the plugin's allow list in a local engine copy. That's quick for the test, but every friend would need the same patch.
- **B.** Copy the plugin into `Plugins/` under new module names, with Linux allowed. That's medium effort and stays in the repo.
- **C.** Build Unreal 5.9 from source and patch the allow list. Option B of the dedicated server plan needs a source build anyway.
- **None of them works:** stop and use playit.gg for play nights. Record why.

**Gate:** two machines on different networks ride together through a code they typed in.

## Phase 1: Shared foundation PR (separate, owner-approved)

The slice guide makes this its own PR because it touches shared files.

- **`ReincarnatedAsAHorse.uproject`:** enable `OnlineServicesEOSGS` and `SocketSubsystemEOS`. Don't enable `OnlineServicesEOS`, because Epic-account login can take over Connect-only login.
- **`Config/DefaultEngine.ini`:**
  ```ini
  [OnlineServices]
  DefaultServices=Epic

  [OnlineServices.EOS.Auth.Login]   ; confirm the section name in Phase 0
  EASAuthEnabled=false

  [/Script/Engine.Engine]
  !NetDriverDefinitions=ClearArray
  +NetDriverDefinitions=(DefName="GameNetDriver",DriverClassName="/Script/SocketSubsystemEOS.NetDriverEOS",DriverClassNameFallback="/Script/OnlineSubsystemUtils.IpNetDriver")
  +NetDriverDefinitions=(DefName="DemoNetDriver",DriverClassName="/Script/Engine.DemoNetDriver",DriverClassNameFallback="/Script/Engine.DemoNetDriver")

  [SocketSubsystemEOS]
  RelayControl=AllowRelays
  ```
  No IDs or secrets go in git.
- **`Tools/server.sh`:**
  - New subcommand: `host`, which starts a listen server for a rendered player.
  - With all six local settings, the game launchers use a gitignored HorseEOS config profile. No credential values appear in the command line.
  - Without `.env.eos`, nothing changes.
- **`HorseGame.Build.cs`:** add `OnlineServicesInterface`, `OnlineServicesCommon` and `EOSShared`, plus `EOSSDK` for `EOS_Connect_CreateDeviceId`.
- **Check:** `./Tools/verify.sh --cold` stays green, and the existing IP probes still pass. That proves the fallback driver works.

## Phase 2: `OnlinePlay` slice

This is a new slice under `Source/HorseGame/Features/OnlinePlay/`, attached through `UPastureFeature`. It has no new key bindings.

- **`UOnlinePlaySubsystem`** (a game-instance subsystem):
  - `Login`: create the device ID once, Connect login, cache the ProductUserId.
  - `Host`:
    - create a lobby with a public, searchable `code` attribute (6 characters, no lookalike letters such as 0/O and 1/I), a bucket, and a maximum of 4 members;
    - then travel the host to the arena with `?listen`.
  - `Join(code)`: find the lobby by code and bucket, join it, read the host's ProductUserId and call `ClientTravel(EOS:<puid>:GameNetDriver:<channel>)`.
    - Confirm the exact URL format from what `NetDriverEOS` logs in Phase 0.
  - `Leave`: leave the lobby. When the host leaves, the host destroys the lobby.
  - Turn every failure into a short message for the menu. If something fails, the player stays where they were.
- **Listen-server readiness:**
  - Check that riding, the spin jump, horse styles and features behave when the server also rides.
  - Add the probe `OnlinePlay ListenHostProbe` over the IP driver: the host and one client each see the other gallop and jump.
- **Unit tests** (`HorseGame.OnlinePlay.*`, no network): code generation and validation, mapping failures to messages, building the travel URL.

## Phase 3: `TrailMenu` changes (owned by the TrailMenu slice)

- Title rows become: `PLAY`, `HOST`, `JOIN FRIENDS`, `SETTINGS`, `QUIT`.
- **Host page:** shows `CODE: H7K3QX`, the number of friends who joined, and `LEAVE`.
- **Join page:**
  - Accepts either a 6-character code or the current IPv4 address. Typed letters become uppercase.
  - Update `ValidAddress` and its test.
  - Show the status on screen: `SIGNING IN… / FINDING RIDE… / CONNECTING… / NO RIDE WITH THAT CODE`.
- Follow the art-direction guide for the menu. Review the result at normal size from the title camera.

## Phase 4: Verification

| Check | How |
|---|---|
| Build, unit tests, IP probes | `./Tools/verify.sh` |
| Listen server | The `OnlinePlay ListenHostProbe` probe |
| 80+ FPS on the **host**, which renders and serves | Rendered gameplay check on the host with 3 clients connected. This blocks publication if it fails. |
| EOS on real networks (manual; needs `.env.eos`) | Two or three homes, `AllowRelays` then `ForceRelays`. Record round-trip time, a late joiner, the host leaving, and a wrong code. |
| Clean failure | With no `.env.eos`, Host and Join by code show `ONLINE PLAY NOT SET UP`, and joining by IP still works. |

CI can't log in to EOS without secrets. The automated tests cover the IP fallback and the logic. Check the EOS path by hand with the two EOS rows in the table above.

## Phase 5: Docs

- **README:** a "Play online" section: set up `.env.eos` once, press Host, share the code. Keep "Run local multiplayer" as it is.
- **`docs/contributing.md`:** "Let's play" first tries to join the host's code when one is configured.

## Risks

| Risk | Mitigation |
|---|---|
| The P2P driver isn't allowed on Linux | The Phase 0 gate and options A to C; playit.gg as the fallback |
| Online Services v2 is Beta | Keep EOS behind `OnlinePlaySubsystem` so the classic `OnlineSubsystemEOS` can replace it, at the cost of Epic-account login |
| Client credentials ship inside builds and the repo is public | Keep them out of git. The client only has the **Peer2Peer** policy, so a leaked ID can do little. Rotate it in the portal if needed. |
| The host's frame rate drops while also serving | Measure in Phase 4. If it misses 80 FPS, offer a dedicated host instead. |
| Relay delay from Oman | Measure in Phase 0. If it's unplayable, use direct connections only, or a dedicated server in the Gulf. |
| Networks that block outbound UDP | Players see a "can't reach Epic" message. Joining by IP is still an option. |

## Order and size

| Phase | Owner | Size | Depends on |
|---|---|---|---|
| 0. Linux test | Owner, for portal and secrets; agent for the test | 1 day | — |
| 1. Shared config and `server.sh` | Integrator | Small PR | Phase 0 passes |
| 2. `OnlinePlay` slice | Agent | 2–3 days | Phase 1 |
| 3. `TrailMenu` Host and code join | Agent | 1 day | Phase 2 API |
| 4. Verification and playtest | Everyone | 1 evening | Phases 2 and 3 |
| 5. Docs | Agent | Small | Phase 4 |
