#!/usr/bin/env bash
# Root-only local backup. Does not stop services or change profiles/network.
set -euo pipefail
if [[ $EUID -ne 0 ]]; then echo 'Run with sudo.' >&2; exit 2; fi
umask 077
backup_dir="/var/backups/cachyvpn/$(date -u +%Y%m%dT%H%M%SZ)-$$"
install -d -m 700 "$backup_dir"
paths=()
for path in usr/bin/grimhook-vpn-client usr/share/dbus-1/services/org.grimhook.VpnClient1.service \
  usr/bin/cachyvpn-daemon usr/lib/qt6/qml/org/cachyvpn/controller \
  usr/share/plasma/plasmoids/org.cachyvpn.widget usr/share/icons/hicolor/scalable/apps/cachyvpn.svg \
  usr/lib/systemd/system/cachyvpn.service usr/share/dbus-1/system.d/org.cachyvpn.Manager1.conf \
  usr/share/polkit-1/actions/org.cachyvpn.policy; do
  if [[ -e "/$path" ]]; then paths+=("$path"); fi
done
if (( ${#paths[@]} )); then tar -C / -cpf "$backup_dir/program.tar" -- "${paths[@]}"; fi
if [[ -d /var/lib/cachyvpn ]]; then tar -C / -cpf "$backup_dir/profiles.tar" var/lib/cachyvpn; fi
printf 'Backup (root only): %s\n' "$backup_dir"
