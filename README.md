# Seafile digART Edition

A redesigned Seafile desktop client for Windows, focused on intuitive synchronization, modern appearance and seamless Windows Explorer integration.

Based on Seafile Client 9.0.22.

## Main interface

![Main dashboard](images/main.png)

## Selective synchronization

![Synchronization manager](images/sync.png)

*Folder names in the synchronization screenshot have been anonymized.*

## Features

### Modern interface

- Redesigned glass-style dashboard.
- Compact library management.
- Consistent dark secondary windows.
- Account storage usage and individual library sizes.
- Recent file activity.
- Direct access to synchronized folders.

### Synchronization

- Unified synchronization manager.
- Simplified first-time setup.
- Individual local destinations for each library.
- Full and selective folder synchronization.
- Automatic conversion between synchronization modes.
- Reconnection to existing local folders.
- Disconnect synchronization without deleting local files.

### Windows Explorer integration

- Custom library folder icons.
- Synchronization overlays for full and selective libraries.
- Explorer navigation shortcuts.
- Automatic library icon configuration.
- Local desktop.ini customization excluded from synchronization.

### Installation

- Windows x64 installer.
- Optional desktop shortcut.
- Automatic startup.
- Automatic application shutdown during uninstallation.
- Account and synchronization settings retained when reinstalling.

## Download

Download the Windows x64 installer from the Releases section of this repository.

## Compatibility

Developed and tested on Windows 11 x64.

Uses the existing Seafile server infrastructure. No customized server installation is required for the tested functionality.

## Known limitations

- In-place upgrades are not currently supported.
- Paused overlay registration is not included in the installer.
- Some dynamic overlay transitions and filesystem edge cases require further verification.

## Source code

Includes the customized desktop client, native synchronization daemon patch, Windows shell extension patch and installer configuration. See [BUILD.md](BUILD.md) for build information.

## Credits

Based on the original Seafile desktop client:

https://github.com/haiwen/seafile-client

Independent modifications by digART.

This is an unofficial edition and is not affiliated with or endorsed by the original Seafile project.

## License

The desktop client retains its original Apache License 2.0.

Additional components and third-party dependencies retain their respective licenses.