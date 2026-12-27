# Changelog

## digART Mod 1.2 · 2026-12-26

Based on Seafile 9.0.22. Changes since the initial public digART edition include the synchronization and recovery work completed before the final dashboard revision.

- **Synchronization** — Improved scheduling of completed small edits and notification processing. Bounded retry work and reduced idle polling when notifications are available. Polling remains a fallback.
- **File recovery** — Pending Windows replacements remain visible after restart. Library status, tray indicators and Explorer overlays take pending work into account. Issues offers review and preservation of competing versions. An unresolved update can block disconnection or uninstall.
- **Dashboard** — The 460 × 562 window groups account, synchronization, library and storage, activity, and actions. It adds clearer transfer rates, a split Manage button, readable metadata, three aligned activity entries, five appearance presets and independent version information.
- **Account and storage** — Refresh covers the active account. Automatic and manual capacity modes show usage separately from individual library size, with explicit handling for missing quota or cached data.
- **Activity and Issues** — Search and filter recent history, switch between server and local activity, and review available recovery actions and file details.
- **Installation** — The x64 installer checks the existing edition, location and stopped processes before upgrading. It preserves the current installation path and startup preference. A fresh setup installs the Visual C++ runtime before Explorer integration. The uninstaller checks for pending replacements.
- **Distribution** — Removed the inherited default address for diagnostic uploads. The optional Explorer repair utility was rebuilt without developer paths. The package includes component notices and links to matching sources.

See [release notes](RELEASE.md) and [upgrade instructions](INSTALL.md).

## 9.0.22 - digART Edition

### Interface

- Redesigned glass dashboard and secondary windows.
- Improved library management and status presentation.
- Added account storage information and recent file activity.

### Synchronization

- Unified first-time setup and synchronization management.
- Configurable per-library destinations.
- Full and selective synchronization conversion.
- Reconnection to populated local destinations.
- Preservation of local files when disconnecting.

### Windows integration

- Automatic custom library folder icons.
- Selective library root synchronization overlays.
- Improved Explorer navigation integration.
- Bidirectional desktop.ini synchronization exclusion.

### Installer

- Windows x64 installation package.
- Simplified onboarding.
- Automatic shutdown during uninstall.
- Improved removal of application files.
- Configuration retention during reinstallation.