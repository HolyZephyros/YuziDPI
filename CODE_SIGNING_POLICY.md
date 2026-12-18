# Code signing policy

Free code signing provided by [SignPath.io](https://signpath.io), certificate by [SignPath Foundation](https://signpath.org).

## Scope & Build Provenance

- Only official Windows release artifacts (`YuziDPI.exe`) built automatically from tagged commits in [`HolyZephyros/YuziDPI`](https://github.com/HolyZephyros/YuziDPI) via [GitHub Actions](.github/workflows/release.yml) (`windows-latest`, MinGW-w64 `g++`) are submitted for signing.
- Local developer builds are never signed with the SignPath Foundation certificate.
- The repository contains 100% open-source code under the [MIT License](LICENSE), along with bundled SIL OFL 1.1 Inter v20 font files and the application icon. No proprietary components or third-party executables are included or signed.

## Team Roles and Members

YuziDPI is maintained by a solo open-source developer with multi-factor authentication (MFA) enforced on both GitHub and SignPath accounts:

- **Authors / Committers:** [HolyZephyros](https://github.com/HolyZephyros)
- **Reviewers:** [HolyZephyros](https://github.com/HolyZephyros)
- **Approvers:** [HolyZephyros](https://github.com/HolyZephyros) *(every release signing request requires manual approval)*

## Privacy Policy

This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it.

YuziDPI collects **no telemetry, analytics, or personal data**. All network connections initiated by the application are strictly limited to user-requested functionality:

1. **Local Proxy Forwarding:** Connections requested by the user's browser or selected local applications through `127.0.0.1`.
2. **Encrypted DNS Resolution (DoH):** Optional DNS-over-HTTPS queries to public DNS resolvers (`8.8.8.8`, `8.8.4.4`, `1.0.0.1`, `9.9.9.9`, `1.1.1.1`) for domains matched by user-configured proxy rules.
3. **Optional Update Check:** When the user enables update checking (`CheckUpdates`, toggleable in the UI), YuziDPI queries the official [GitHub Releases API](https://api.github.com/repos/HolyZephyros/YuziDPI/releases/latest) once at startup to check for newer releases.

## System Changes & Uninstallation

- **System Proxy (`HKCU`):** While active, YuziDPI configures the current user's Windows Internet Settings PAC/proxy to `127.0.0.1` and automatically restores direct connection (`ProxyEnable=0`) when stopped, exited, or on Windows shutdown.
- **Autostart (`HKCU\...\Run`):** Disabled by default on fresh installations; only written if the user explicitly toggles **Start with Windows** in the UI.
- **Uninstallation:** YuziDPI is a portable single-file executable requiring no installer or kernel drivers. To uninstall, turn off **Start with Windows** (if enabled), exit the application, delete `YuziDPI.exe`, and optionally remove `%APPDATA%\YuziDPI`.
