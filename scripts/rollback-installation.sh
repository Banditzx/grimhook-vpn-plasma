#!/usr/bin/env bash
# Restores program files only. Profiles are preserved unless explicitly requested.
set -euo pipefail
if [[ $EUID -ne 0 || $# -lt 1 || $# -gt 2 ]]; then
  echo 'Usage: sudo rollback-installation.sh /var/backups/cachyvpn/BACKUP [--restore-profiles]' >&2
  exit 2
fi
backup_dir=$(realpath -- "$1")
if [[ "$backup_dir" != /var/backups/cachyvpn/* || ! -f "$backup_dir/program.tar" ]]; then
  echo 'Not a CachyVPN program backup.' >&2; exit 2
fi
if [[ ${2:-} != '' && ${2:-} != --restore-profiles ]]; then echo 'Unknown option.' >&2; exit 2; fi
if [[ ${2:-} == --restore-profiles && ! -f "$backup_dir/profiles.tar" ]]; then
  echo 'No profile backup.' >&2; exit 2
fi
printf 'Rollback stops CachyVPN and interrupts its connection.\n'
read -r -p 'Continue? [y/N] ' response
[[ "$response" == y || "$response" == Y ]] || exit 0
systemctl stop cachyvpn.service
tar -C / -xpf "$backup_dir/program.tar"
if [[ ${2:-} == --restore-profiles ]]; then
  read -r -p 'Replace current private profiles with backup? [y/N] ' response
  if [[ "$response" == y || "$response" == Y ]]; then tar -C / -xpf "$backup_dir/profiles.tar"; fi
fi
systemctl daemon-reload
systemctl start cachyvpn.service
printf 'Program restored. Reload Plasma manually when convenient.\n'
