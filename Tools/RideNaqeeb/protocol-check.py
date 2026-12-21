#!/usr/bin/env python3
"""Verify matching clients join and earlier incompatible protocols are rejected."""

import asyncio
import os
from pathlib import Path
import tempfile


ROOT = Path(__file__).resolve().parents[2]
ENGINE = Path(os.environ.get("UE_ROOT", Path.home() / ".local/opt/UnrealEngine-5.9.0")) / "Engine"
EDITOR = ENGINE / "Binaries/Linux/UnrealEditor"
PROJECT = ROOT / "ReincarnatedAsAHorse.uproject"
PORT = int(os.environ.get("PROTOCOL_PORT", "19870"))
COMMON = [
    "-NoSteam", "-nullrhi", "-nosound", "-unattended", "-DisablePython", "-NoVerifyGC",
    "-NoAssetRegistryCacheWrite", "-stdout", "-FullStdOutLogOutput",
    "-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False",
]


async def start(label, args, log_dir):
    process = await asyncio.create_subprocess_exec(
        str(EDITOR), str(PROJECT), *args, *COMMON, cwd=ROOT,
        stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.STDOUT,
    )
    return process, label, log_dir / label


async def wait_for(process, label, path, marker):
    assert process.stdout is not None
    with path.open("wb") as log:
        while line := await process.stdout.readline():
            log.write(line)
            if marker in line.decode(errors="replace"):
                return
    raise RuntimeError(f"{label} exited before {marker!r}; see {path}")


async def main():
    (ROOT / "build").mkdir(exist_ok=True)
    log_dir = Path(tempfile.mkdtemp(prefix="spin-protocol-", dir=ROOT / "build"))
    processes = []
    try:
        host = await start("host", ["/Engine/Maps/Entry", "-server", f"-port={PORT}", "-multihome=127.0.0.1"], log_dir)
        processes.append(host[0])
        await asyncio.wait_for(wait_for(*host, f"listening on port {PORT}"), 45)

        current = await start("current", [f"127.0.0.1:{PORT}", "-game"], log_dir)
        processes.append(current[0])
        old_clients = []
        for version in ("1.0.0.2", "1.0.0.3", "1.0.0.4"):
            old = await start(f"old-{version}", [
                f"127.0.0.1:{PORT}", "-game",
                f"-ini:Game:[/Script/EngineSettings.GeneralProjectSettings]:ProjectVersion={version}",
            ], log_dir)
            processes.append(old[0])
            old_clients.append(old)
        await asyncio.wait_for(asyncio.gather(
            wait_for(*current, "Welcomed by server"),
            *(wait_for(*old, "Server is incompatible with the local version of the game") for old in old_clients),
        ), 45)
        print(f"PASS matching client joined and old protocols were rejected ({log_dir})")
    finally:
        for process in processes:
            if process.returncode is None:
                try:
                    process.terminate()
                except ProcessLookupError:
                    pass
        try:
            await asyncio.wait_for(asyncio.gather(*(process.wait() for process in processes)), 5)
        except TimeoutError:
            for process in processes:
                if process.returncode is None:
                    try:
                        process.kill()
                    except ProcessLookupError:
                        pass
            await asyncio.gather(*(process.wait() for process in processes))


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except (OSError, RuntimeError, TimeoutError) as error:
        raise SystemExit(str(error))
