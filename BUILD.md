# Building digART Mod 1.2 for Windows x64

The release uses Seafile 9.0.22, digART Mod 1.2 and Windows file version 1.2.0.2. The installer and client share [digart-version.h](src/digart-version.h). Keep the upstream version in the protocol and build definitions.

## Inputs

Use a new local working directory with a short ASCII path without spaces. Use the source ZIP or check out tag `v9.0.22-digart.1.2` with Git line-ending conversion disabled. These instructions assume the project is in a subdirectory called `src`. Start in that directory.

The release used Visual Studio 2026 Build Tools with the x64 C++ compiler and Windows SDK, Qt 6.8.3 for MSVC 2022 x64, Python 3.14, vcpkg and Inno Setup 6.7. The staging script requires Python 3.11 or later. Keep all build outputs outside synchronized folders.

1. Place the Qt kit including WebEngine, Core5Compat, tools and translations under `../sdk/Qt`. Use [vcpkg.json](vcpkg.json) for the x64-windows native SDK. Point `../sdk/Library` at the installed triplet containing include and lib.
2. Copy the four directories under [native-source](native-source) beside the client directory. Keep their names. The build uses headers from `seafile` and `libsearpc`. The shipped daemon corresponds to `engine-rc4`, which already contains the earlier synchronization and recovery changes. The old patches under extensions are historical.
3. Prepare `../payload` using the file names and hashes in [the packaging inventory](packaging/Windows-x64.sha256). Use the verified runtime from a clean test installation of this release. Copy only listed program files, including Qt resources and plugins. Supply the Explorer DLL from `%ProgramData%\SeafileExt` under `ShellExtension` and Microsoft Visual C++ x64 redistributable 14.51.36247.0 under `Redist`. Setup uses the latter temporarily. The component notices come from this repository.
4. For dependency builds, see [third-party sources](https://github.com/digart11/seafile-client/releases/download/v9.0.22-digart.1.2/Seafile-digART-Mod-1.2-Third-Party-Sources.zip) including Qt, native ports and their patches. Microsoft components require separately licensed SDKs or redistributables.

## Client and installer

From an x64 Native Tools Command Prompt in the client source directory, run each command in order and stop on failure.

```bat
python -I -B scripts\graphite-build.py all
scripts\graphite-guard.cmd
scripts\build-shell-helper.cmd
python -I -B scripts\stage-release.py
ISCC.exe "/DPayloadDir=%CD%\..\dist" "/DOutputPath=%CD%\..\release" installer\Seafile-digART.iss
```

The first command derives import libraries from the runtime DLLs and builds the applet. The next two build the recovery check and Explorer repair utility. Staging requires an absent `../dist` and checks the runtime hashes. It reports any differing locally built client and helper binaries. The installer includes the packaged notices. Keep debug symbols and compiler output private.

## Native components

The release reused the validated daemon with SHA-256 `d1cf97688752c52895de44e9a36f716af6e672c4b1c2851bb168ed3f51f2a499`. To build a separate daemon for development, install CMake and make curl.exe, tar.exe and NMake available. Use the same x64 prompt, SDK and runtime.

```bat
python -I -B scripts\graphite-native.py imports
python -I -B scripts\graphite-sdk-fetch.py
scripts\graphite-sdk-config.cmd
python -I -B scripts\graphite-native.py
```

The build writes `../daemon-rc4/seaf-daemon.exe` separately. Use the x64 Visual Studio projects under libsearpc and seafile-shell-ext/windows/extensions for those components. Rebuilds can differ with SDKs, timestamps, link metadata and component versions. The checksums identify the distributed files. A fully independent build of all dependencies from scratch has not been verified.

## Upstream starting points

| Component | Revision |
|---|---|
| [Desktop client](https://github.com/haiwen/seafile-client) | 7b5a95ac |
| [Seafile](https://github.com/haiwen/seafile) | af6539cebf8484fcd07a4cab7ddfdfc425034a76 |
| [Explorer extension](https://github.com/haiwen/seafile-shell-ext) | 55bb7f225af38d5e4d931b4c67cb22ef2363866f |
| [libsearpc](https://github.com/haiwen/libsearpc) | 3a4548697a498c951bd421248bcbdb1873f7616d |

The tagged tree contains the digART changes. See [component licenses](licenses/distribution/README.txt) and [installation and upgrade notes](INSTALL.md).
