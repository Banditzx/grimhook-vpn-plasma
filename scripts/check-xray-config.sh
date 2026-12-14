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
    for routing in all selected; do
        args=("--emit-config=$mode")
        [[ "$routing" == selected ]] && args+=(--routing-selected)
        "$TEST" "${args[@]}" > "$temp"
        if ! "$XRAY_BIN" run -test -config "$temp" >/dev/null 2>&1; then
            echo "FAIL: Xray rejects $mode / $routing." >&2
            exit 1
        fi
    done
    rm -f -- "$temp"
    trap - EXIT
done

echo "PASS: Xray accepts synthetic XHTTP TLS and REALITY/PQV with full/selected routing. No VPN was started."
