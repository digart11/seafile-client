# Seafile · digART Mod 1.2

[![Upstream Seafile 9.0.22](https://img.shields.io/badge/Seafile-9.0.22-2475b4)](https://github.com/haiwen/seafile-client)
[![digART Mod 1.2](https://img.shields.io/badge/digART_Mod-1.2-207764)](https://github.com/digart11/seafile-client/releases/tag/v9.0.22-digart.1.2)
![Windows x64](https://img.shields.io/badge/Windows-x64-396192)

An independent Windows desktop client based on **Seafile 9.0.22**. The **1.2** version identifies the digART modifications. The client keeps the upstream protocol version.

**[Download the Windows x64 installer](https://github.com/digart11/seafile-client/releases/download/v9.0.22-digart.1.2/Seafile-digART-Mod-1.2-x64-Setup.exe)** · [Checksums](https://github.com/digart11/seafile-client/releases/download/v9.0.22-digart.1.2/SHA256SUMS.txt) · [Install or upgrade](INSTALL.md) · [Release notes](RELEASE.md)

![Dashboard showing a synchronized sample library, transfer rates, storage and recent activity](images/dashboard.png)

*The screenshot uses fictional account and file data.*

## Working with the client

- **Refresh** updates the active account’s libraries, storage information and recent activity. **Pause** and **Resume** control automatic synchronization for all accounts.
- **Manage** opens synchronization settings for the selected library. Its arrow offers **Sync now** and other library commands. Use **Open folder** for the local location.
- **Account storage** shows usage across libraries. Choose the percentage to use the server quota or a manual capacity. See **Settings → Show library details** for the selected library’s size.
- **View all** opens activity history. **Issues** helps investigate blocked replacements and conflicting versions. Preserve copies before choosing a resolution.
- **Settings → Appearance** controls the five presets, accent, transparency and glass effects.

See [changes since the initial edition](CHANGELOG.md), [limitations and recovery](INSTALL.md#limitations-and-recovery) and [build instructions](BUILD.md).

## Source and licenses

[Client and native sources](https://github.com/digart11/seafile-client/releases/download/v9.0.22-digart.1.2/Seafile-digART-Mod-1.2-Source.zip) · [Third-party sources](https://github.com/digart11/seafile-client/releases/download/v9.0.22-digart.1.2/Seafile-digART-Mod-1.2-Third-Party-Sources.zip) · [Notices](licenses/distribution/README.txt)

This unofficial project builds on work by Seafile Ltd. and upstream contributors. The client uses the [Apache License 2.0](LICENSE). The native daemon uses [GPLv2 with an OpenSSL exception](licenses/Seafile-Daemon.txt). The shell extension and libsearpc carry their own Apache notices. See [NOTICE](NOTICE).

The Windows package uses dynamically linked Qt 6.8.3 under LGPLv3 and other LGPL components. You may replace compatible libraries, modify them for your own use and reverse engineer the application to debug those modifications. See the installed Licenses folder and the linked source archives for component terms and rebuild materials.
