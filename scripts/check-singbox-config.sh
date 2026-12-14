#!/usr/bin/env bash
set -euo pipefail
REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TEST_BINARY="$REPO_DIR/build/cachyvpn-tests"
[[ -x "$TEST_BINARY" ]] || { echo 'Build the project first.' >&2; exit 1; }
command -v sing-box >/dev/null || { echo 'sing-box is required.' >&2; exit 1; }
TMP_DIR="$(mktemp -d)"
chmod 700 "$TMP_DIR"
trap 'rm -rf -- "$TMP_DIR"' EXIT
umask 077
for protocol in trojan-tcp vless tuic hysteria2; do
    for routing in all selected; do
        for network in tun proxy; do
            for dns in dual ipv4; do
                args=("--emit-config=$protocol")
                [[ "$routing" == selected ]] && args+=(--routing-selected)
                [[ "$network" == proxy ]] && args+=(--proxy)
                [[ "$dns" == ipv4 ]] && args+=(--ipv4-only)
                "$TEST_BINARY" "${args[@]}" > "$TMP_DIR/config.json"
                if ! sing-box check -c "$TMP_DIR/config.json" >"$TMP_DIR/check.log" 2>&1; then
                    echo "FAIL: sing-box rejects $protocol / $routing / $network / $dns." >&2
                    exit 1
                fi
            done
        done
    done
    echo "PASS: $protocol: full/selected routing, TUN/proxy, both IPv4 policies. No VPN started."
done
