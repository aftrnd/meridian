# Meridian

Meridian plays the Windows games in your Steam library on a Mac. It is in beta.

Download Meridian, buy a license and get support at **https://meridian.nejack.com**.

## What this repository holds

- **Releases.** Engine releases (`vX.Y.Z-engine`) hold the engine that Meridian downloads and installs by itself, and `meridian-engine-vX.Y.Z-engine-source.zip`: the build scripts and patches at that tag, with the source of the engine's LGPL and GPL parts. App releases (`vX.Y.Z`) hold the Meridian download.
- **The source that the open-source licenses require:** the scripts that build and package both engines, Meridian's patches to Wine, FEX, DXMT, DXVK, Mesa, MoltenVK and SPIRV-Cross, its fork of DepotDownloader, and its stand-in for Wine's CoreMessaging DLL. The tag for each engine release (for example `v5.0.0-engine`) marks the files that engine was built from.
- **The issue tracker:** bug reports, and players' reports of how games run in Meridian, kept as one issue per game.

The Meridian app's own source code is not in this repository, and this repository doesn't take pull requests. Bug reports and reports of how a game runs are welcome as issues.

## Two engines

| | Runs | On | Built by |
|---|---|---|---|
| **Meridian Engine 5** (`v5.Y.Z-engine`) | as ARM64 code, without Rosetta | macOS 27 or later | [Scripts/engine-next/](Scripts/engine-next/) |
| **The legacy engine** (`v4.Y.Z-engine`) | as x86_64 code, through Rosetta 2 | macOS 15 to 27 | [Scripts/engine/](Scripts/engine/) |

Meridian 0.28 and later use engine 5 where macOS can run it, and the legacy engine elsewhere or when you choose it in Settings. Earlier versions of Meridian use the legacy engine. Each engine has its own releases.

## Reporting how a game runs, or a problem

Open a [new issue](https://github.com/aftrnd/meridian/issues/new/choose) and pick the form that fits:

- **A game runs well**, **A game runs with issues** or **A game doesn't start**, for a game. Each asks for the game's Steam store link and your versions of Meridian and the Meridian Engine.
- **Bug report**, for a part of Meridian itself.

Every game has one issue, named as Steam names the game. A script (`.github/scripts/compat-reports.mjs`) files each report there as a comment and closes the report, so the title you type doesn't matter and a game is never listed twice. The issue keeps the two engines' results apart, by the engine version in each report, and is labelled with how the game runs on Meridian Engine 5 once somebody has reported it there. A game's issue is open while there is something to fix. When a fix ships, the issue is closed with the version that has it; a problem reported from that version or a later one opens it again. The script also writes every game's counts to `community.json` on the `compat-data` branch.

Issues are public, so:

- **Never post a license key or an email address** in an issue or a comment, yours or anyone else's.
- Don't attach the diagnostics zip. It can contain Steam names, so email it to support@nejack.com with the issue number.

Questions about a purchase, a license, a refund or privacy go to support at https://meridian.nejack.com/support, not to an issue. To report a security problem, see [SECURITY.md](SECURITY.md).

## Building engine 5

Everything in this engine is ARM64. Wine is the Wine project's own release, 12.0-rc2, with Meridian's patches. FEX translates the x86 code of Windows programs. DXMT draws Direct3D 10 and 11 with Metal; DXVK draws Direct3D 8 and 9, and Mesa's KosmicKrisp driver draws Vulkan for it and for Vulkan games. The versions and digests of all sources are in `Scripts/engine-next/env.sh`, and the header of each script says what it builds and why.

You need an Apple silicon Mac with macOS 27, Xcode with its Metal toolchain (`xcodebuild -downloadComponent MetalToolchain`) and Homebrew, then:

```sh
brew install meson ninja cmake bison flex pkgconf glslang llvm libclc spirv-llvm-translator spirv-tools dotnet xz
sudo install -d -o "$USER" /opt/meridian-next-build
```

In this order, all in `Scripts/engine-next/`:

| Step | Script |
|---|---|
| Fetch the sources and the llvm-mingw toolchain, and check each | `fetch.sh` |
| The libraries Wine loads: FreeType, GMP, nettle, libtasn1, GnuTLS, KosmicKrisp, GLib, GStreamer, SDL2 | `build-deps.sh` |
| Wine | `build-wine.sh` |
| FEX, as Wine's x86 emulators | `build-fex.sh` |
| DXMT, and the LLVM 15 it links | `build-dxmt.sh` |
| DXVK's Direct3D 8 and 9 | `build-dxvk.sh` |
| Put it together and sign its loader | `install.sh` |
| Pack it as Meridian downloads it, with every part's license | `package.sh`, then `package.sh archive` |

macOS starts an ARM64 Wine loader only if its signature carries Apple's `com.apple.developer.cross-architecture-support` entitlement, and Apple grants that to an App ID through a provisioning profile. To run what you built, you need a profile of your own for it; `install.sh` says where to put it. The `run-*.sh` scripts test the result.

## Building the legacy engine

This engine's Wine and the libraries it loads are x86_64 and run under Rosetta 2; its DepotDownloader is an arm64 program. It is built on an Apple silicon Mac from Wine 11.0 as CodeWeavers publishes it in the CrossOver 26.3.0 source, with Meridian's patches, plus DXMT, MoltenVK, DXVK's Direct3D 9, the Khronos Vulkan loader, Mesa's KosmicKrisp driver and the libraries Wine uses. The Vulkan loader is built twice: for the Mac, and for Windows as the engine's `vulkan-1.dll`, in place of Wine's own, so that Vulkan layers load in games (Steam's overlay is one). DXMT, MoltenVK and DXVK are built from their projects' source with the patches in `Scripts/engine/patches/`. The header of each script says what it builds and why.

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
| `Scripts/engine-next/patches/wine/`, `Scripts/engine/patches/wine/`, `Scripts/engine/patches/wine-unverified/` | LGPL-2.1-or-later, like Wine |
| `Scripts/engine-next/patches/dxmt/` | LGPL-2.1-or-later, like DXMT since v0.81 |
| `Scripts/engine-next/patches/fex/`, `Scripts/engine-next/patches/mesa/` | MIT, like FEX and the Mesa files they change |
| `Scripts/coremessaging/` | LGPL-2.1-or-later, like the Wine code it is based on |
| `Scripts/engine/patches/dxmt/` | MIT, like DXMT up to v0.80 |
| `Scripts/engine/patches/moltenvk/`, `Scripts/engine/patches/spirv-cross/` | Apache-2.0, like MoltenVK and SPIRV-Cross |
| `Scripts/engine-next/patches/dxvk/`, `Scripts/engine/patches/dxvk/` | zlib, like DXVK |
| `Scripts/depotdownloader/` | GPL-2.0, like DepotDownloader |
| Everything else (the build scripts, the smoke tests and the script that files game reports) | MIT, see [LICENSE](LICENSE) |

Each of those directories has its own `LICENSE` file. The third-party components inside the engines are listed, with their licenses, in [engine-5-licenses/NOTICES.txt](engine-5-licenses/NOTICES.txt) for engine 5 and in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md) for the legacy engine.
