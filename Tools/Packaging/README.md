# Desktop client packages

Use Unreal Engine 5.9 and Python 3.11 or newer. Commit the packaging candidate first so each archive can carry the exact source revision. Run the command for the client you want from the project root.

| Client | Build host | Command |
| --- | --- | --- |
| Windows x64 | Windows with the Visual Studio C++ toolchain | `python Tools/Packaging/package.py win64 --engine "G:/Epic Games/UE_5.9"` |
| macOS arm64 | Apple Silicon Mac with native Python, Xcode and its Metal Toolchain | `python3 Tools/Packaging/package.py mac --engine "/Users/Shared/Epic Games/UE_5.9"` |
| Linux x86-64 | Linux with the native UE toolchain, or Windows with Unreal's Linux target support and the matching cross-compile SDK | `python3 Tools/Packaging/package.py linux --engine /path/to/UE_5.9` |

`UE_ROOT` can replace `--engine`. Shipping is the default. Use `--configuration Development` for a package with logging and profiling, and `--output` to choose a new output directory. The default output is under `build/packages`. Each build includes a staging log, an extracted client for inspection, a download archive, and a SHA-256 checksum. The Mac package checks the main executable with `lipo` and rejects Intel and universal game binaries.

The cooker includes Pine Valley and Unreal's cooked shader libraries. Pipeline caches recorded on real hardware are a separate playtest step. Public test builds leave EOS credentials out. Direct IP is the ready-to-test multiplayer path.

The launcher icon and splash use an original low-poly portrait based on the [Naqeeb profile reference](../../Art/References/Naqeeb/profile.png). Unreal consumes the Windows ICO in `Build/Windows`, the Mac ICNS in `Build/Mac`, and the shared BMP in `Content/Splash`.

Extract the archive outside the source checkout and follow [PLAYTEST.txt](PLAYTEST.txt). Verify the OS launcher, the Trail Menu and a ride in Pine Valley, then try hosting or joining by IP with a second client from the same source revision. Record the [rendered gameplay check](../../docs/contributing.md#rendered-gameplay-check) before release, with the platform, configuration and hardware used.

Upload only the test archive and its checksum to a GitHub prerelease pinned to the verified source revision, then link those downloads from the pull request. Label cross-built archives separately until they have been run on the target OS. Use [Epic's Linux requirements](https://dev.epicgames.com/documentation/unreal-engine/linux-development-requirements-for-unreal-engine) for the current SDK and Vulkan driver requirements.
