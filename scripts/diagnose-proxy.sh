#!/usr/bin/env bash
set -euo pipefail

# Read-only diagnostic. Does not read /var/lib/cachyvpn/profiles.json or
# /run/cachyvpn/*.json, and never invokes an unproxied Internet request.
printf 'CachyVPN local HTTP proxy diagnostic\n'
printf 'Service state: '
systemctl is-active cachyvpn.service 2>/dev/null || true

if [[ -e /sys/class/net/cachyvpn0 ]]; then
    printf 'TUN: sing-box (cachyvpn0)\n'
elif [[ -e /sys/class/net/cachyvpnx0 ]]; then
    printf 'TUN: Xray (cachyvpnx0)\n'
else
    printf 'TUN: absent (normal when TUN is turned off)\n'
fi

if ! command -v ss >/dev/null 2>&1 || ! command -v curl >/dev/null 2>&1; then
    printf 'Install packages providing ss (iproute2) and curl.\n' >&2
    exit 2
fi

for port in 2080 19083 19084; do
    if ss -H -ltn "( sport = :${port} )" | grep -q '^LISTEN'; then
        printf '127.0.0.1:%s: listener present\n' "$port"
    else
        printf '127.0.0.1:%s: no listener\n' "$port"
    fi
done

printf '\n'
printf 'Test routing via a LOCAL HTTP proxy only (not direct traffic).\n'
printf 'Xray TUN uses a private, authenticated health proxy on 19084; do not test it using curl.\n'
printf 'For Trojan/TUIC/Hysteria2 with TUN on use 19083; with TUN off use 2080.\n'
printf 'For VLESS XHTTP/Xray turn off TUN to use 2080 for manual testing.\n'
printf 'No VPN credentials will be read by this diagnostic script.\n'

if [[ ! -t 0 ]]; then
    printf 'Non-interactive session: skipping outbound HTTPS check.\n'
    exit 0
fi
read -r -p 'Test HTTPS through local proxy on port [2080/19083], or Enter to skip: ' port
case "$port" in
    2080|19083) ;;
    "") printf 'Skipped.\n'; exit 0 ;;
    *) printf 'Unsupported test port.\n' >&2; exit 2 ;;
esac
printf 'Requesting https://example.com via 127.0.0.1:%s (no direct fallback).\n' "$port"
curl --no-progress-meter --noproxy '' --proxy "http://127.0.0.1:${port}" \
    --connect-timeout 5 --max-time 15 -o /dev/null \
    -w 'Proxy test: HTTP %{http_code}; elapsed %{time_total}s\n' \
    https://example.com/ || { printf 'Proxy test failed: examine status in widget.\n'; exit 1; }
