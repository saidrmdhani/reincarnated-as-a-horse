#!/usr/bin/env python3
"""Cook a desktop client, then archive it with its source revision and checksum."""

import argparse
import hashlib
import os
from pathlib import Path
import platform
import plistlib
import shutil
import subprocess
import sys
import tarfile


ROOT = Path(__file__).resolve().parents[2]
PROJECT = "ReincarnatedAsAHorse"
TARGETS = {
    "win64": ("Win64", "x64", ("Windows",)),
    "mac": ("Mac", "arm64", ("Darwin",)),
    "linux": ("Linux", "x64", ("Linux", "Windows")),
}


def validate_launchers(stage, target):
    if target == "mac":
        apps = list(stage.glob("*.app"))
        if len(apps) != 1:
            raise ValueError("Expected one application bundle in the Mac archive.")
        contents = apps[0] / "Contents"
        with (contents / "Info.plist").open("rb") as file:
            executable = plistlib.load(file)["CFBundleExecutable"]
        if Path(executable).name != executable:
            raise ValueError("The Mac bundle has an invalid executable name.")
        actual_arch = subprocess.check_output(
            ["lipo", "-archs", str(contents / "MacOS" / executable)], text=True
        ).strip()
        if actual_arch != "arm64":
            raise ValueError(f"The Mac executable must be arm64. Found: {actual_arch}")
        if not list((contents / "UE" / PROJECT / "Content" / "Paks").glob("*.utoc")):
            raise ValueError("The Mac app has no cooked game content.")
    if target == "win64" and not (stage / f"{PROJECT}.exe").is_file():
        raise ValueError("The Win64 launcher is missing from the UAT archive.")
    if target == "linux":
        launcher = stage / f"{PROJECT}.sh"
        if not launcher.is_file():
            raise ValueError("The Linux launcher is missing from the UAT archive.")
        # A Windows cross-build cannot set Unix modes on the staged files.
        launcher.chmod(0o755)
        script = launcher.read_bytes()
        if b"\r\n" in script:
            launcher.write_bytes(script.replace(b"\r\n", b"\n"))
        binaries = list((stage / PROJECT / "Binaries" / "Linux").glob(f"{PROJECT}*"))
        if not any(binary.is_file() for binary in binaries):
            raise ValueError("The Linux game binary is missing from the UAT archive.")
        for binary in binaries:
            if binary.is_file() and not binary.suffix:
                binary.chmod(0o755)


def archive_client(stage, target, output, name):
    if target == "mac":
        archive = output / f"{name}.zip"
        subprocess.run(
            ["ditto", "-c", "-k", "--sequesterRsrc", "--keepParent", str(stage), str(archive)],
            check=True,
        )
    elif target == "linux":
        archive = output / f"{name}.tar.gz"
        with tarfile.open(archive, "x:gz", compresslevel=3) as bundle:
            bundle.add(stage, arcname=name, filter=linux_modes)
    else:
        archive = Path(shutil.make_archive(str(output / name), "zip", stage.parent, stage.name))
    with archive.open("rb") as file:
        digest = hashlib.file_digest(file, "sha256").hexdigest()
    archive.with_name(f"{archive.name}.sha256").write_text(
        f"{digest}  {archive.name}\n", encoding="ascii", newline="\n"
    )
    print(f"Download: {archive}", flush=True)


def linux_modes(entry):
    # Preserve executable bits even when the archive is produced on Windows.
    if entry.isfile() and (entry.name.endswith(".sh") or "/Binaries/Linux/" in entry.name):
        if not Path(entry.name).suffix or entry.name.endswith(".sh"):
            entry.mode |= 0o111
    return entry


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", choices=TARGETS)
    parser.add_argument("--engine", type=Path, default=os.environ.get("UE_ROOT"))
    parser.add_argument("--output", type=Path, help="New directory for this package and log")
    parser.add_argument("--configuration", choices=("Shipping", "Development"), default="Shipping")
    args = parser.parse_args()
    unreal_target, architecture, hosts = TARGETS[args.target]
    host = platform.system()
    if host not in hosts:
        parser.error(f"{args.target} packaging requires {' or '.join(hosts)}.")
    if args.target == "mac" and platform.machine() != "arm64":
        parser.error("Use a native arm64 Python on an Apple Silicon Mac.")
    if not args.engine:
        parser.error("Pass --engine or set UE_ROOT to the Unreal Engine installation.")
    launcher = args.engine.resolve() / "Engine" / "Build" / "BatchFiles"
    uat = launcher / ("RunUAT.bat" if host == "Windows" else "RunUAT.sh")
    if not uat.is_file():
        parser.error(f"Unreal Automation Tool is missing: {uat}")
    revision = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
    if subprocess.run(["git", "diff", "--quiet", "HEAD", "--"], cwd=ROOT).returncode:
        parser.error("Commit the tracked changes before building a revision-labelled download.")
    name = f"{PROJECT}-{args.target}-{architecture}-{revision[:10]}"
    if args.configuration == "Development":
        name += "-development"
    output = (args.output or ROOT / "build" / "packages" / name).resolve()
    output.mkdir(parents=True, exist_ok=False)
    uat_archive = output / "uat"
    command = [
        str(uat), "BuildCookRun", f"-project={ROOT / (PROJECT + '.uproject')}",
        f"-platform={unreal_target}", f"-clientarchitecture={architecture}",
        f"-clientconfig={args.configuration}", f"-archivedirectory={uat_archive}",
        "-build", "-cook", "-stage", "-pak", "-iostore", "-archive",
        "-unattended", "-noP4", "-nodebuginfo",
    ]
    if args.target == "win64":
        command.append("-prereqs")
    if args.target == "mac":
        # Without the package step, UAT archives the app before Xcode adds the game content.
        command.append("-package")
    log = output / "package.log"
    print(f"Unreal packaging log: {log}", flush=True)
    with log.open("wb") as file:
        subprocess.run(command, cwd=ROOT, stdout=file, stderr=subprocess.STDOUT, check=True)
    # UAT may archive straight into the destination or add a platform directory.
    suffix = {"win64": ".exe", "linux": ".sh", "mac": ".app"}[args.target]
    launcher_glob = "*.app" if args.target == "mac" else f"{PROJECT}{suffix}"
    candidates = [uat_archive, *(path for path in uat_archive.iterdir() if path.is_dir())]
    stages = [path for path in candidates if any(path.glob(launcher_glob))]
    if len(stages) != 1:
        raise ValueError("Expected one platform launcher in the UAT archive.")
    validate_launchers(stages[0], args.target)
    stage = stages[0].rename(output / name)
    shutil.copyfile(Path(__file__).with_name("PLAYTEST.txt"), stage / "PLAYTEST.txt")
    (stage / "BUILD-REVISION.txt").write_text(
        f"{revision}\n{unreal_target} {architecture} {args.configuration}\n", encoding="ascii"
    )
    archive_client(stage, args.target, output, name)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f"Packaging failed: {error}")
