#!/usr/bin/env bash
# Offline by default; --allow-direct-network explicitly permits network tests.
# Read-only network diagnostics: do not print subscription URLs or VPN credentials.
set -u

printf 'CachyVPN network diagnostics (read-only)\n'
printf 'Service: '
if systemctl is-active --quiet cachyvpn.service; then echo active; else echo inactive; fi

printf '\nTUN interface status:\n'
for name in cachyvpn0 cachyvpnx0; do
  if [[ -d "/sys/class/net/$name" ]]; then
    printf '  %s: %s\n' "$name" "$(cat "/sys/class/net/$name/operstate" 2>/dev/null || echo unknown)"
  else
    printf '  %s: absent\n' "$name"
  fi
done

if command -v ip >/dev/null 2>&1; then
  printf '\nSelected IPv4 route device (informational, nftables/policy rules may differ): '
  route=$(ip -4 route get 1.1.1.1 2>/dev/null | head -n 1)
  if [[ "$route" =~ (^|[[:space:]])dev[[:space:]]+([^[:space:]]+) ]]; then
    printf '%s\n' "${BASH_REMATCH[2]}"
  else
    printf 'unavailable\n'
  fi
fi

if [[ "${1:-}" != "--allow-direct-network" ]]; then
  printf '\nOffline diagnosis only. No DNS queries or HTTPS requests were sent.\n'
  printf 'Explicit network test (may bypass VPN): %s --allow-direct-network\n' "$0"
  exit 0
fi

printf '\nSystem DNS resolution: '
if timeout 8 getent ahostsv4 cp.cloudflare.com >/dev/null 2>&1; then
  echo OK
else
  echo FAILED
fi

if command -v curl >/dev/null 2>&1; then
  printf 'System HTTPS IPv4 (no HTTP proxy): '
  result=$(curl -4 --noproxy '*' --max-time 12 --connect-timeout 6 --silent --output /dev/null --write-out '%{http_code}' 'https://cp.cloudflare.com/generate_204' 2>/dev/null)
  if [[ "$result" == "204" ]]; then echo OK; else echo "FAILED (HTTP ${result:-000})"; fi
  printf 'System HTTPS IPv6 (no HTTP proxy): '
  result=$(curl -6 --noproxy '*' --max-time 12 --connect-timeout 6 --silent --output /dev/null --write-out '%{http_code}' 'https://cp.cloudflare.com/generate_204' 2>/dev/null)
  if [[ "$result" == "204" ]]; then echo OK; else echo "unavailable/failed (HTTP ${result:-000})"; fi
else
  echo 'curl missing: skipping HTTPS tests'
fi

printf '\nNotes:\n'
printf '%s\n' \
  ' - Server latency in the widget tests the proxy, not the browser route.' \
  ' - HTTPS OK alone cannot prove that traffic used the VPN.' \
  ' - If server health is OK but system HTTPS or DNS fails, inspect TUN/routing/DNS.' \
  ' - Disable NekoBox and other VPN services during testing.' \
  ' - This report contains no subscription links, passwords or proxy configs.'
