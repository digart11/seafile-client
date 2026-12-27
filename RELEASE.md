# Seafile 9.0.22 · digART Mod 1.2

**Windows x64** · Stable release · Unsigned installer

[Download setup](https://github.com/digart11/seafile-client/releases/download/v9.0.22-digart.1.2/Seafile-digART-Mod-1.2-x64-Setup.exe) · [Install or upgrade](https://github.com/digart11/seafile-client/blob/v9.0.22-digart.1.2/INSTALL.md) · [Checksums](https://github.com/digart11/seafile-client/releases/download/v9.0.22-digart.1.2/SHA256SUMS.txt)

This independent edition retains upstream Seafile 9.0.22 and uses **1.2** for the digART changes.

## Since the initial public edition

- See transfer rates, last synchronization, the current library and account usage together in the compact dashboard. Choose from five appearance presets.
- Refresh the active account from the header. Use Manage for a single library and switch between the server quota and a manual storage comparison.
- Review recent file changes and filter activity by operation. Issues shows blocked replacements and helps preserve competing versions.
- Improved scheduling and notification handling reduce unnecessary polling when subscriptions are available. Pending file replacements survive restart and remain visible until resolved.
- Setup checks for running processes, preserves recognized registrations and startup preferences, and guards uninstall when replacement work is pending.

![Dashboard with fictional sample data](https://raw.githubusercontent.com/digart11/seafile-client/v9.0.22-digart.1.2/images/dashboard.png)

## Upgrade notes

Finish transfers, resolve pending items and choose **Quit** in the tray before running setup. Use the registered installation location. Back up important data. Other editions and in-place downgrades are outside the supported upgrade path.

The installer SHA-256 is `2c7a0fe9e13f7c8ad7d00f051029bb96517c61941f537743d3e37c13f5ae880a`.

Windows Sandbox testing used the registered desktop client with a synthetic account and a local protocol test service. Both transfer directions were verified by file hash. The tests cover installation behavior and the exercised API paths. Production servers, SSO providers, multi-user deployments and every recovery condition were outside the test.

[Changelog](https://github.com/digart11/seafile-client/blob/v9.0.22-digart.1.2/CHANGELOG.md) · [Client and native sources](https://github.com/digart11/seafile-client/releases/download/v9.0.22-digart.1.2/Seafile-digART-Mod-1.2-Source.zip) · [Third-party sources](https://github.com/digart11/seafile-client/releases/download/v9.0.22-digart.1.2/Seafile-digART-Mod-1.2-Third-Party-Sources.zip) · [Licenses](https://github.com/digart11/seafile-client/blob/v9.0.22-digart.1.2/licenses/distribution/README.txt)
