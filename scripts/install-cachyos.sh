#!/usr/bin/env bash
set -euo pipefail

# Run as a normal user on CachyOS KDE Plasma 6.
if [[ ${EUID} -eq 0 ]]; then
    echo "Run this script as your regular user (it calls sudo only to install)." >&2
    exit 1
fi

WIDGET_INSTALL=ON
if [[ ${1:-} == --backend-only ]]; then
    WIDGET_INSTALL=OFF
elif [[ $# -gt 0 ]]; then
    echo "Usage: $0 [--backend-only]" >&2
    exit 2
fi
REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

if systemctl is-active --quiet cachyvpn.service; then
    echo "WARNING: upgrading will restart CachyVPN and interrupt any VPN connection."
    read -r -p "Continue upgrade? [y/N] " answer
    if [[ "$answer" != "y" && "$answer" != "Y" ]]; then
        echo "Cancelled without changes."
        exit 0
    fi
fi

sudo pacman -S --needed --noconfirm \
    base-devel cmake ninja pkgconf qt6-base qt6-declarative qt6-tools \
    polkit sing-box kirigami plasma5support kdialog python dbus openssl curl

cmake -S "$REPO_DIR" -B "$REPO_DIR/build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_LIBDIR=lib \
    -DCACHYVPN_INSTALL_WIDGET="$WIDGET_INSTALL"
cmake --build "$REPO_DIR/build" --parallel
ctest --test-dir "$REPO_DIR/build" --output-on-failure
python3 "$REPO_DIR/tests/check_project.py"
"$REPO_DIR/scripts/check-singbox-config.sh"
if command -v xray >/dev/null 2>&1; then
    "$REPO_DIR/scripts/check-xray-config.sh"
fi
if ! command -v xray >/dev/null 2>&1; then
    echo "INFO: VLESS XHTTP requires Xray-core separately: paru -S xray"
    echo "      Other protocols continue to work without Xray."
fi
# Back up installed program and private profiles before replacing program files.
# Existing profiles are preserved; legacy settings keep full routing by default.
sudo "$REPO_DIR/scripts/backup-installation.sh"
sudo cmake --install "$REPO_DIR/build"
sudo systemctl daemon-reload
sudo systemctl enable cachyvpn.service
sudo systemctl restart cachyvpn.service
if ! sudo systemctl is-active --quiet cachyvpn.service; then
    echo "CachyVPN service failed to start. Inspect: sudo journalctl -u cachyvpn.service -n 50" >&2
    exit 1
fi
if [[ "$WIDGET_INSTALL" == OFF ]]; then
    echo "Installed Grimhook VPN system backend. Add/update the widget separately using the .plasmoid archive."
    exit 0
fi
if command -v kbuildsycoca6 >/dev/null 2>&1; then
    kbuildsycoca6 --noincremental >/dev/null 2>&1 || true
fi

# A user-installed copy takes precedence over /usr/share and can make a new
# system version look unchanged. Do not silently delete user-owned files.
if [[ -d "$HOME/.local/share/plasma/plasmoids/org.cachyvpn.widget" ]]; then
    echo "WARNING: a second user-level CachyVPN widget is present at:" >&2
    echo "  $HOME/.local/share/plasma/plasmoids/org.cachyvpn.widget" >&2
    echo "It may override this system installation. Move it aside manually if needed." >&2
fi

# Reload the panel to release the previously loaded QML widget and plugin.
# Only touch the current user's Plasma shell, never the whole KDE session.
if systemctl --user is-active --quiet plasma-plasmashell.service; then
    response="n"
    if [[ -t 0 ]]; then
        read -r -p "Reload KDE Plasma panel now to show the new CachyVPN UI? [Y/n] " response || response="n"
    fi
    if [[ "$response" == "" || "$response" == "y" || "$response" == "Y" ]]; then
        if systemctl --user restart plasma-plasmashell.service; then
            echo "KDE Plasma shell reloaded; panel widgets should now use the new code."
        else
            echo "WARNING: Plasma shell reload failed. Please sign out and back in." >&2
        fi
    else
        echo "To reload the panel later, run: systemctl --user restart plasma-plasmashell.service"
    fi
else
    echo "KDE Plasma shell not running as a user service. Sign out and back in to reload widgets."
fi

echo
printf '%s\n' \
    "Installed CachyVPN manager and Plasma widget." \
    "If the widget still shows the old layout, run: systemctl --user restart plasma-plasmashell.service" \
    "Right click your KDE panel -> Add Widgets -> find CachyVPN -> add to panel." \
    "Click the small shield then the gear, or right-click -> Configure CachyVPN." \
    "Only ONE protocol can run at a time; disconnect before switching." \
    "Diagnostics: systemctl status cachyvpn.service" \
    "State meanings: process started != VPN handshake verified (see README)."
