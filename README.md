# Meridian

Meridian plays the Windows games in your Steam library on a Mac. It is in beta.

Download Meridian, buy a license and get support at **https://meridian.nejack.com**.

## What this repository holds

- **Releases.** Engine releases (`vX.Y.Z-engine`) hold the engine that Meridian downloads and installs by itself, and `meridian-engine-vX.Y.Z-engine-source.zip`: the build scripts and patches at that tag, with the source of the engine's LGPL and GPL parts. App releases (`vX.Y.Z`) hold the Meridian download.
- **The source that the open-source licenses require:** the scripts that build and package the engine, Meridian's patches to Wine, DXMT, MoltenVK, SPIRV-Cross and DXVK, its fork of DepotDownloader, and its stand-in for Wine's CoreMessaging DLL. The tag for each engine release (for example `v4.4.4-engine`) marks the files that engine was built from.
- **The issue tracker:** bug reports, and players' reports of how games run in Meridian, kept as one issue per game.

The Meridian app's own source code is not in this repository, and this repository doesn't take pull requests. Bug reports and reports of how a game runs are welcome as issues.

## Reporting how a game runs, or a problem

Open a [new issue](https://github.com/aftrnd/meridian/issues/new/choose) and pick the form that fits:

- **A game runs well**, **A game runs with issues** or **A game doesn't start**, for a game. Each asks for the game's Steam store link and your versions of Meridian and the Meridian Engine.
- **Bug report**, for a part of Meridian itself.

Every game has one issue, named as Steam names the game. A script (`.github/scripts/compat-reports.mjs`) files each report there as a comment and closes the report, so the title you type doesn't matter and a game is never listed twice. A game's issue is open while there is something to fix. When a fix ships, the issue is closed with the version that has it; a problem reported from that version or a later one opens it again. The script also writes every game's counts to `community.json` on the `compat-data` branch.

Issues are public, so:

- **Never post a license key or an email address** in an issue or a comment, yours or anyone else's.
- Don't attach the diagnostics zip. It can contain Steam names, so email it to support@nejack.com with the issue number.

Questions about a purchase, a license, a refund or privacy go to support at https://meridian.nejack.com/support, not to an issue. To report a security problem, see [SECURITY.md](SECURITY.md).

## Building the engine

The engine's Wine and the libraries it loads are x86_64 and run under Rosetta 2; its DepotDownloader is an arm64 program. It is built on an Apple silicon Mac from Wine 11.0 as CodeWeavers publishes it in the CrossOver 26.3.0 source, with Meridian's patches, plus DXMT, MoltenVK, DXVK's Direct3D 9, the Khronos Vulkan loader, Mesa's KosmicKrisp driver and the libraries Wine uses. The Vulkan loader is built twice: for the Mac, and for Windows as the engine's `vulkan-1.dll`, in place of Wine's own, so that Vulkan layers load in games (Steam's overlay is one). DXMT, MoltenVK and DXVK are built from their projects' source with the patches in `Scripts/engine/patches/`. The header of each script says what it builds and why.

You need Xcode with its Metal toolchain (`xcodebuild -downloadComponent MetalToolchain`; MoltenVK and DXMT build with it) and Homebrew, then:

```sh
brew install meson ninja cmake bison flex autoconf automake libtool mingw-w64 coreutils gh pkgconf \
             glslang llvm libclc spirv-llvm-translator spirv-tools dotnet
```

| Step | Script |
|---|---|
| x86_64 libraries: GnuTLS, nettle, GMP, FreeType, SDL2, MoltenVK (with the patches in `Scripts/engine/patches/moltenvk/` and `spirv-cross/`), GLib, GStreamer | `Scripts/engine/build-deps.sh` |
| Wine, with the patches in `Scripts/engine/patches/wine/` | `Scripts/engine/build-wine.sh` |
| DXMT, with the patches in `Scripts/engine/patches/dxmt/`, and the LLVM 15 it links | `Scripts/engine/build-dxmt.sh` |
| DXVK's d3d9, the Vulkan loader (for the Mac, and as `vulkan-1.dll` for Windows) and KosmicKrisp | `Scripts/engine/build-d3d9.sh` |
| Assemble, relink, sign and pack the engine | `Scripts/engine/package-engine.sh` |
| Headless smoke tests | `Scripts/engine/smoke/smoke-test.sh` |

`bash Scripts/engine/publish-engine.sh vX.Y.Z-engine --no-upload` runs every step in order. Everything is built under `BUILD_ROOT`, set in `Scripts/engine/env.sh`, except DepotDownloader, which `Scripts/build-depotdownloader.sh` builds in a temporary folder. The current scripts use `/opt/meridian-engine-build`, which you make once with `sudo install -d -o "$USER" /opt/meridian-engine-build`; the scripts at the `v4.3.2-engine` tag used `~/meridian-engine-build`. `Scripts/engine/install-local.sh` installs the result into this Mac's copy of Meridian.

`package-engine.sh` also builds Meridian's DepotDownloader fork (`Scripts/build-depotdownloader.sh`, see [its README](Scripts/depotdownloader/README.md)), the CoreMessaging stand-in (`Scripts/build-coremessaging.sh`), and two small helpers that are Meridian's own code and are not published here, `meridian-dpapi.exe` and `meridian-wine-accessory.dylib`. Without those two it stops at that step. Wine, the libraries and the graphics layers build without them.

## Licenses

| Files | License |
|---|---|
| `Scripts/engine/patches/wine/`, `Scripts/engine/patches/wine-unverified/` | LGPL-2.1-or-later, like Wine |
| `Scripts/coremessaging/` | LGPL-2.1-or-later, like the Wine code it is based on |
| `Scripts/engine/patches/dxmt/` | MIT, like DXMT |
| `Scripts/engine/patches/moltenvk/`, `Scripts/engine/patches/spirv-cross/` | Apache-2.0, like MoltenVK and SPIRV-Cross |
| `Scripts/engine/patches/dxvk/` | zlib, like DXVK |
| `Scripts/depotdownloader/` | GPL-2.0, like DepotDownloader |
| Everything else (the build scripts, the smoke tests and the script that files game reports) | MIT, see [LICENSE](LICENSE) |

Each of those directories has its own `LICENSE` file. The third-party components inside the engine, and their licenses, are listed in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
