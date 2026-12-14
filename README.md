# CachyVPN — Grimhook VPN for KDE Plasma

**Source:** https://github.com/Banditzx/grimhook-vpn-plasma

A VPN client that puts server selection and connection controls in your KDE panel.
Designed for **CachyOS / Arch Linux and KDE Plasma 6**.

**Developer:** [Banditzx](https://github.com/Banditzx) · **License:** [MIT](LICENSE)

## What it does

- Import VPN connection links and SUB subscription URLs.
- Manage servers and select one active connection at a time.
- Use Trojan, TUIC, Hysteria2 and standard VLESS through sing-box.
- Use VLESS XHTTP / Reality through the optional Xray-core backend.
- Choose system TUN mode or a local HTTP proxy.
- Check whether the selected proxy can reach an HTTPS endpoint.
- Configure the widget in native Plasma settings with light and dark themes.

A successful proxy check does not prove that every application uses the VPN.

## Selective routing

Open the widget settings → **Сеть**. Choose **Весь трафик через VPN** for full
routing, or **Только ресурсы из списка** for a VPN allowlist. Add domains,
IPv4/IPv6 addresses or CIDR networks, optionally add a comment, and click
**Сохранить правила**. You can edit, disable or delete individual rows.

A domain includes its subdomains. Enter `example.com`, not a URL or page path.
Only enabled entries use the VPN in list mode. Other destinations go directly;
an empty list means all normal destinations go directly. DNS queries for selected
domains are handled by the VPN engine; its own connectivity check always uses VPN.
Both routing modes use TUN. Manual HTTP proxy mode is a separate advanced option.

Stop the connection before changing rules. Saving does not connect automatically.
Your list survives restarts and switching back to full mode. Old settings keep
their previous mode on upgrade; no VPN credentials or preset resource lists are shipped.

For domain rules, use system DNS: a browser's own DoH can bypass the domain mapping.
After changing modes, restart applications that cached DNS answers. Add external
CDN/login/API domains separately if a website needs them. This is destination
routing, not a way to include individual applications. Direct DNS currently uses
Cloudflare DoH; it needs to be reachable without the VPN.

No kill switch is provided. If the entire VPN engine stops, selected resources
may also fall back to the system's normal route. The no-direct-fallback regression
check covers a failed remote VPN transport while the local engine remains running.
Full TUN behaviour on a user's real network still needs validation.

## Выборочная маршрутизация

В настройках **Сеть** выбери **Только ресурсы из списка**, добавь нужные домены,
IP или подсети и нажми **Сохранить правила**. Только включённые записи пойдут
через VPN, всё остальное — напрямую. Домен включает поддомены. Пустой список
означает прямое подключение ко всем обычным ресурсам. Для возврата к полному VPN
выбери **Весь трафик через VPN** и сохрани. Список при этом останется.

Правила редактируются после отключения VPN. Режимы используют системный TUN;
ручной прокси находится отдельно в подробностях подключения. Защищённый DNS
браузера может обходить доменные правила; используй системный DNS. При смене
режима перезапусти браузер, если остались старые DNS-ответы. Kill Switch отсутствует.

## Grimhook VPN service

**Grimhook VPN** is the developer's subscription-based VPN service.
Official Telegram bot: **[@grimhook_vpn_bot](https://t.me/grimhook_vpn_bot)**.
Use it to purchase a subscription, obtain connection details, check subscription
status and traffic usage, or contact the administrator.

The client is free and open-source. A service subscription is purchased separately.
Compatible third-party subscription URLs and connection links can also be used.
You may use, modify and redistribute the client under the [MIT license](LICENSE).

## Release status

Version **0.4.0** is a **release candidate**. Package revision: **1**.
Read the limitations below before relying on system-wide VPN routing.

## Install the binary package

    sudo pacman -U ./cachyvpn-0.4.0-1-x86_64.pkg.tar.zst
    sudo systemctl enable --now cachyvpn.service

Add CachyVPN from the Plasma widget chooser. Open its settings, import a compatible
subscription or connection link, select a server and start the connection. After an upgrade, reload the panel
when convenient or log out and back in. The service does not connect automatically.
Do not run CachyVPN TUN alongside another VPN TUN such as NekoBox.

## Build from source

Build dependencies: base-devel, cmake, ninja, qt6-base, qt6-declarative.
Runtime: systemd, dbus, polkit, qt6-base, qt6-declarative, kirigami,
plasma-workspace, ca-certificates and sing-box >= 1.14.9.
Optional: Xray-core for VLESS XHTTP / Reality (tested with 26.11.9).

    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_LIBDIR=lib -DBUILD_TESTING=OFF
    cmake --build build --parallel
    sudo bash scripts/backup-installation.sh
    sudo cmake --install build
    sudo systemctl daemon-reload
    sudo systemctl enable --now cachyvpn.service

Default source tests need python, dbus, openssl, curl and sing-box.
Enable them by configuring with -DBUILD_TESTING=ON, rebuild, then run ctest.

## Limits

This is a release candidate. No kill switch. A successful proxy check does not
prove system-wide VPN routing. IPv4 DNS compatibility is enabled by default for
sing-box; it keeps IPv6 TUN interception. Intermittent transfer failures remain
under investigation; live host TUN validation instead of NekoBox is pending.
Existing profiles are not automatically regenerated. Back up profiles before
reimporting or changing them. Do not share subscription URLs or profile secrets.

This application requires a compiled C++ QML module and privileged system service.
It is distributed as a Linux application package, not a standalone KDE Store
.plasmoid install. Install distribution packages through the package manager.

## Кратко по-русски

CachyVPN — VPN-клиент для панели KDE Plasma 6 на CachyOS / Arch Linux.
Импортируй ссылку сервера или SUB-подписку, выбери сервер и управляй
подключением из виджета. Поддерживаются sing-box и дополнительный Xray-core.

Разработчик — **[Banditzx](https://github.com/Banditzx)**.
Код свободный, лицензия **[MIT](LICENSE)**. Сервис **Grimhook VPN** доступен
через **[@grimhook_vpn_bot](https://t.me/grimhook_vpn_bot)**;
подписка на сервис оплачивается отдельно. Можно использовать совместимые
серверы других провайдеров. Это приложение с системной службой и C++-плагином,
а не самостоятельный архив `.plasmoid`.

## Other projects by Banditzx

- **[TabLink](https://www.tablink.by)** — www.tablink.by
- **[Grimhook VPN](https://t.me/grimhook_vpn_bot)** — VPN service and Telegram bot

Made in Belarus.
