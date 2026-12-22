#!/usr/bin/env python3
"""Drive the rendered trail menu with controller keys through a join and leave."""

import asyncio
import configparser
import os
from pathlib import Path
import socket
import tempfile

ROOT = Path(__file__).resolve().parents[2]
ENGINE = Path(os.environ.get("UE_ROOT", Path.home() / ".local/opt/UnrealEngine-5.9.0")) / "Engine"
EDITOR = ENGINE / "Binaries/Linux/UnrealEditor"
PROJECT = ROOT / "ReincarnatedAsAHorse.uproject"
COMMON = [
    "-NoSteam", "-nosound", "-unattended", "-DisablePython", "-NoVerifyGC",
    "-NoAssetRegistryCacheWrite", "-stdout", "-FullStdOutLogOutput",
    "-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False",
]


async def start(args):
    return await asyncio.create_subprocess_exec(
        str(EDITOR), str(PROJECT), *args, *COMMON, cwd=ROOT,
        stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.STDOUT,
    )


async def record(process, path, marker=None, ready=None):
    found = False
    with path.open("wb") as log:
        while line := await process.stdout.readline():
            log.write(line)
            if marker and marker in line.decode(errors="replace"):
                found = True
                if ready and not ready.done():
                    ready.set_result(None)
    if ready and not ready.done():
        ready.set_exception(RuntimeError(f"server exited before listening; see {path}"))
    return found


async def main():
    (ROOT / "build").mkdir(exist_ok=True)
    log_dir = Path(tempfile.mkdtemp(prefix="trail-gamepad-", dir=ROOT / "build"))
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    processes = []
    readers = []
    try:
        host = await start([
            "/Game/Features/PineValley/PineTrail", "-server", "-nullrhi",
            f"-port={port}", "-multihome=127.0.0.1",
        ])
        processes.append(host)
        ready = asyncio.get_running_loop().create_future()
        readers.append(asyncio.create_task(record(host, log_dir / "host", f"listening on port {port}", ready)))
        await asyncio.wait_for(ready, 60)
        client = await start([
            "-game", "-RenderOffscreen", "-windowed", "-ResX=1600", "-ResY=900", "-NoVSync",
            "-TrailMenuJoinProbe", "-TrailMenuGamepadProbe", "-TrailMenuRumbleProbe", "-TrailMenuKeysProbe",
            f"-GameUserSettingsINI={log_dir / 'GameUserSettings.ini'}", f"-TrailProbePort={port}",
        ])
        processes.append(client)
        reader = asyncio.create_task(record(client, log_dir / "client", "TrailMenuJoinProbe PASS"))
        readers.append(reader)
        await asyncio.wait_for(client.wait(), 120)
        if client.returncode != 0 or not await reader:
            raise RuntimeError(f"controller menu probe failed; see {log_dir / 'client'}")
        saved = configparser.ConfigParser()
        saved.read(log_dir / "GameUserSettings.ini")
        if not saved.has_option("Feedback", "Rumble") or abs(saved.getfloat("Feedback", "Rumble") - 1) > .001:
            raise RuntimeError(f"vibration setting was not saved to the isolated config; see {log_dir}")
        if not saved.has_option("PaddockKeys", "Release") or saved.get("PaddockKeys", "Release") != "M":
            raise RuntimeError(f"Paddock key was not saved to the isolated config; see {log_dir}")
        print(f"PASS settings, keyboard remapping, office, menu join, back, open and leave ({log_dir})")
    finally:
        for process in processes:
            if process.returncode is None:
                try:
                    process.terminate()
                except ProcessLookupError:
                    pass
        try:
            await asyncio.wait_for(asyncio.gather(*(p.wait() for p in processes)), 5)
        except TimeoutError:
            for process in processes:
                if process.returncode is None:
                    process.kill()
            await asyncio.gather(*(p.wait() for p in processes))
        await asyncio.gather(*readers, return_exceptions=True)


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except (OSError, RuntimeError, TimeoutError) as error:
        raise SystemExit(str(error))
