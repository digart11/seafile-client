# Installing or upgrading digART Mod 1.2

[Windows x64 installer](https://github.com/digart11/seafile-client/releases/download/v9.0.22-digart.1.2/Seafile-digART-Mod-1.2-x64-Setup.exe) · [SHA-256 checksums](https://github.com/digart11/seafile-client/releases/download/v9.0.22-digart.1.2/SHA256SUMS.txt)

## Before installing

Use a 64-bit Windows PC with administrator access. This independent build is unsigned. Download it from the project release page and verify the file before opening it.

```powershell
Get-FileHash -Algorithm SHA256 .\Seafile-digART-Mod-1.2-x64-Setup.exe
```

The expected SHA-256 is `2c7a0fe9e13f7c8ad7d00f051029bb96517c61941f537743d3e37c13f5ae880a`. Stop if it differs.

## New installation

1. Run setup and choose the installation location. Allow the Microsoft Visual C++ x64 runtime to finish. Offline Windows images can take several minutes.
2. Start Seafile, sign in to your server and select a local parent folder.
3. Choose your libraries and full or selective synchronization. Verify the destination for each library before confirming.
4. Check the tray dashboard, local folder and server for the expected files. Open **Issues** if any transfer or pending replacement needs attention.

## Upgrade from the original digART edition

The supported path is an in-place update of the registered Windows x64 digART edition. The initial public 9.0.22 edition and the later 9.0.23.4 edition were tested. The installer also recognizes the earlier 9.0.23 registration and the 1.2 release candidate. Those are previous edition identifiers. The upstream client and protocol version remain 9.0.22.

1. Finish transfers and resolve outstanding replacements. For important data, verify server revisions and save a coordinated offline backup of the client profile, library destinations and files, along with a matching server checkpoint.
2. Choose **Quit** from the tray menu. Close the client in every active Windows session. Closing the dashboard alone leaves it running.
3. Run setup over the recognized installation. Keep the registered location. The installer preserves your startup preference and existing user data.
4. Start Seafile. Verify the account, selected libraries, paths, storage and recent activity. Check a small test file in both directions.

Setup can refuse to continue when ownership, the installation directory, shell registration or running processes cannot be verified. Keep the installed copy intact and resolve the reported condition. Other editions and mixed installations have no supported automatic migration path.

## Limitations and recovery

- The storage meter describes the account. A manual capacity changes the comparison only. It cannot raise a server quota or change disk space. Cached usage can be stale.
- Some glass effects depend on Windows composition, accessibility settings and remote sessions. Explorer can limit the number of icon overlays.
- Notifications and transfer timing depend on the server, network and file locks. A history entry alone does not prove every local replacement completed.
- Preserve competing versions before applying a recovery decision. A pending replacement can remain after closing the dashboard or restarting. Keep recovery copies and journals intact.
- Quit before uninstalling through Windows Installed apps. The uninstaller checks the recovery helper and stopped profiles. If it reports pending or unreadable state, resolve the issue or repair the installation. Do not force removal.
- Uninstall does not replace a backup. Older installers do not recognize the new version as an in-place downgrade. For rollback, isolate the client, preserve newer edits separately, and restore matching pre-upgrade application, profile, library and server snapshots together. Never open a pending replacement queue with an older engine.

A disposable test with a settled profile retained account state and local files through uninstall and reinstallation of the previous public edition. That check does not establish compatibility with every production server or profile.
