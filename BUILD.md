# Build information

## Target platform

Windows x64

## Development tools

- Visual Studio 2026 Build Tools
- MSBuild
- Qt 6.8.3 (MSVC 2022 x64)
- Qt VS Tools / QtMsBuild
- vcpkg
- Inno Setup 6

## Upstream source revisions

| Component | Repository | Revision |
|---|---|---|
| Desktop client | https://github.com/haiwen/seafile-client | 7b5a95ac |
| Native daemon | https://github.com/haiwen/seafile | af6539cebf8484fcd07a4cab7ddfdfc425034a76 |
| Shell extension | https://github.com/haiwen/seafile-shell-ext | 55bb7f225af38d5e4d931b4c67cb22ef2363866f |
| libsearpc | https://github.com/haiwen/libsearpc | 3a4548697a498c951bd421248bcbdb1873f7616d |

## Native components

The extensions directory contains patches for the native daemon
and Windows shell extension.

Check out the matching upstream revisions before applying the patches.

Native daemon:

    git apply --check native-daemon.patch
    git apply native-daemon.patch

Shell extension:

    git apply --check selective-root-overlays.patch
    git apply selective-root-overlays.patch

Use the full path to each patch when applying it from its component repository.

## Desktop client

Build seafile-client.sln using the Release x64 configuration.

Configure QtMsBuild, QtInstall and native dependencies for your
development environment.

## Installer

The installer configuration is located in:

    installer/Seafile-digART.iss

The PayloadDir and OutputPath preprocessor definitions can be
overridden when invoking the Inno Setup compiler.

The payload must contain the compiled application, native daemon,
shell extension, required runtime libraries and resources.

## Build verification

The distributed application binaries were built and tested on Windows 11.

The public build configuration has been adjusted to remove local
development paths. A complete clean build from the published source
has not yet been independently verified.

This document describes the development environment and source
revisions; it is not yet a complete reproducible build guide.