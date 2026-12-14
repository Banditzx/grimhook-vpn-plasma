#!/usr/bin/env bash
set -euo pipefail

BASE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TEST="$BASE/build/cachyvpn-tests"
if [[ ! -x "$TEST" ]]; then
    echo "Missing built parser/config test: $TEST" >&2
    exit 1
fi
XRAY_BIN="${XRAY_BIN:-xray}"
if ! command -v "$XRAY_BIN" >/dev/null 2>&1; then
    echo "SKIP: Xray is not installed; XHTTP needs the optional xray package."
    exit 77
fi

for mode in xray-tun xray-proxy xray-reality; do
    temp="$(mktemp --suffix=.json)"
    chmod 600 "$temp"
    trap 'rm -f -- "$temp"' EXIT
    "$TEST" "--emit-config=$mode" > "$temp"
    if ! "$XRAY_BIN" run -test -config "$temp" >/dev/null 2>&1; then
        echo "FAIL: installed Xray rejects the generated synthetic $mode config." >&2
        echo "Check Xray version, XHTTP and TUN support. No VPN was started." >&2
        exit 1
    fi
    rm -f -- "$temp"
    trap - EXIT
done

echo "PASS: Xray accepts synthetic XHTTP TLS and REALITY/PQV configurations. No VPN was started."
