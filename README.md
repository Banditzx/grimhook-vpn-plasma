# Grimhook VPN for KDE Plasma

A VPN client for the KDE panel, with full or selective routing, subscription
imports and native desktop settings.

**Developer:** [Banditzx](https://github.com/Banditzx) · **License:** [MIT](LICENSE)

Version **0.5.1**, preview release. Source: https://github.com/Banditzx/grimhook-vpn-plasma

## Installation

**No terminal needed on CachyOS / Arch x86_64:** install the release `.plasmoid`,
open the widget and click **Установить системную часть**. Confirm the installation
in KDE, then authorize with your administrator password. The installer downloads
the exact GitHub Release package pinned by SHA-256 inside the widget, backs up
existing files and profiles, and installs it using pacman. It restarts the
Grimhook service; an active Grimhook connection will stop. It never connects a
VPN automatically. NekoBox is not changed.

Use **Установить из файла…** to select the matching backend `.pkg.tar.zst`
without downloading it. The same checksum validation applies. GUI installation
requires Python 3, `plasma5support`, `kdialog`, Polkit and pacman. Other systems
use the source installation below. Closing the widget does not interrupt an
installation already started. Errors and cancellation appear in the widget.

To update: update the widget through KDE's downloader, then click
**Обновить системную часть** in **Внешний вид**. The button installs the backend
release pinned by that widget. It does not execute Git branches, silently
upgrade packages, or follow arbitrary URLs. An AUR package is not published by
this project yet; GitHub releases do not automatically become pacman updates.


There are two components:

1. **Widget:** `grimhook-vpn-0.5.1.plasmoid`. Pure QML, installable from KDE's
   widget downloader or locally. Requires **Plasma 6.2+** and its standard D-Bus
   QML module. It has no application-specific compiled QML plugin.
2. **System backend:** the privileged controller plus an unprivileged user-session
   client. Install this separately to import profiles and connect. Without it,
   the widget opens normally and shows installation instructions.

### Widget

On OpenDesktop/KDE Store the widget belongs to **Plasma 6 Extensions**.
Locally, install without sudo:

```bash
kpackagetool6 --type Plasma/Applet --install ./grimhook-vpn-0.5.1.plasmoid
```

To update an existing user installation:

```bash
kpackagetool6 --type Plasma/Applet --upgrade ./grimhook-vpn-0.5.1.plasmoid
```

Add **Grimhook VPN** from the panel's widget chooser.

### Backend on CachyOS / Arch Linux

Download the backend package from the project's releases, then:

```bash
sudo pacman -U ./grimhook-vpn-backend-0.5.1-1-x86_64.pkg.tar.zst
sudo systemctl enable --now cachyvpn.service
```

The prebuilt backend targets x86_64 and Qt 6.12+. The widget itself is independent
of CPU architecture. Other Linux distributions can build the backend from source.

If you previously installed the system files from source, update with the source
installer instead of forcing pacman to overwrite unmanaged files:

```bash
bash scripts/install-cachyos.sh --backend-only
```

The source installer creates private program/profile backups. Root service names
and `/var/lib/cachyvpn` storage are retained for compatibility. Existing servers,
subscriptions and routing rules are preserved. Installation does not connect a VPN.

### Backend from source

Build dependencies: a C++17 compiler, CMake, Ninja, Qt 6.6+ Core/DBus/Network
development files. Runtime: Linux, systemd, D-Bus, Polkit, CA certificates,
sing-box >= 1.14.9. Xray-core is optional for VLESS XHTTP / Reality
(tested with 26.11.9). Plasma/Kirigami are only needed by the widget.

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_LIBDIR=lib \
  -DBUILD_TESTING=OFF -DCACHYVPN_INSTALL_WIDGET=OFF
cmake --build build --parallel
sudo bash scripts/backup-installation.sh
sudo cmake --install build
sudo systemctl daemon-reload
sudo systemctl enable --now cachyvpn.service
```

The per-user client is activated automatically by the session D-Bus service.
It preserves the subscription size/deadline limits, strict TLS and manual
redirect policy. All network-routing mutations still require Polkit through
the system daemon. The widget never executes installation commands.

## Using the client

- Open the widget's native settings and import a subscription or connection link.
- Choose a server or protocol, then connect from the panel.
- Only one connection may run at a time; disconnect before switching.
- Trojan, TUIC, Hysteria2 and standard VLESS use sing-box.
- VLESS XHTTP / Reality uses the optional Xray-core backend.
- A successful server check does not prove routing for every application.

Do not run two VPN TUN clients simultaneously, including NekoBox.

## Selective routing

In **Сеть**, choose **Весь трафик через VPN**, or **Только ресурсы из списка**.
Add domains, IPv4/IPv6 addresses or CIDR networks and click **Сохранить правила**.
Rows can be edited, disabled and removed, with optional comments.

A domain includes its subdomains. Enter `example.com`, not a URL or page path.
Only enabled entries use the VPN in list mode. Other destinations go directly;
an empty list means all normal destinations go directly. DNS for selected domains
is handled by the engine; its own server check always uses the VPN.
Both routing modes use TUN. Manual HTTP proxy mode is a separate advanced option.

Stop the connection before changing rules. Lists survive restarts and switching
back to full mode. Old settings keep their previous mode on upgrade. No real
profiles, credentials or preset resource lists are included in the downloads.

Use system DNS for domain rules: a browser's own DoH can bypass domain mapping.
After switching modes, restart applications that cached DNS answers. Add external
CDN/login/API domains separately if a website needs them. Direct DNS currently
uses Cloudflare DoH and needs to be reachable without the VPN.

There is **no kill switch**. If the entire engine stops, selected resources may
also use the normal system route. Tests cover a failed remote transport while
the local engine stays running. The user's real network still requires validation.

## Build the widget archive

No compilation is needed for the frontend:

```bash
python3 scripts/build-plasmoid.py --backend-package ./grimhook-vpn-backend-0.5.1-1-x86_64.pkg.tar.zst
```

The resulting `dist/grimhook-vpn-0.5.1.plasmoid` contains only QML, metadata,
configuration, icons, the Python installer and the MIT license. Upload this file to the widget store.
Publish backend binaries separately through the project's releases.

## Development checks

Default tests require Python, qt6-tools (`qdbus6`), D-Bus, OpenSSL, curl and
sing-box. Xray tests are skipped if Xray is absent. Configure with
`-DBUILD_TESTING=ON`, rebuild, and run `ctest --test-dir build --output-on-failure`.
The optional `CACHYVPN_UI_AUDIT=ON` checks require Plasma development packages.
They render both themes, exercise routing saves through the real user bridge,
install the .plasmoid with kpackagetool6, and test the missing-backend screen.
The legacy application QML plugin is deliberately unavailable in these tests.

For an optional local TUN smoke with no Internet uplink:

```bash
python3 tests/test_resource_tun.py --test-binary build/cachyvpn-tests
```

This test creates private user/network/mount namespaces and verifies that host
routes and DNS remain unchanged. It does not use real profiles.

## Grimhook VPN service

Grimhook VPN is the developer's subscription-based service. The client is free
and also accepts compatible third-party servers and subscriptions. Service
access is purchased separately: https://t.me/grimhook_vpn_bot

## Other projects by Banditzx

- **[TabLink](https://www.tablink.by)**
- **[Grimhook VPN](https://t.me/grimhook_vpn_bot)**

Made in Belarus.

## Publishing releases

Run `python3 scripts/build-release.py` as a regular Arch Linux user with build
dependencies installed. It creates a clean source archive, a backend package,
a `.plasmoid` with the package checksum embedded, a PKGBUILD and SHA256SUMS.
The source archive excludes build output and the generated checksum manifest
so that the backend and its checksum do not depend on each other.
A development `.plasmoid` built without `--backend-package` still works with an
existing backend, but cannot install a backend: it has no trusted checksum.

The `Build release` workflow runs on a version tag matching metadata (e.g.
`v0.5.1`), tests the code, builds the two components and creates a **draft**
GitHub Release. Review the assets and publish it. The exact backend filename
must remain unchanged. The installer only downloads from that public release;
a draft/missing release produces a visible error and leaves the system alone.
Upload only the `.plasmoid` to the Plasma 6 Extensions store entry.
