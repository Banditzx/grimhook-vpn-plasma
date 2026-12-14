#!/usr/bin/env bash
set -euo pipefail

# Offline schema check of a fake Trojan profile; does not start a VPN.
REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TEST_BINARY="$REPO_DIR/build/cachyvpn-tests"
if [[ ! -x "$TEST_BINARY" ]]; then
    echo "Build the project first; $TEST_BINARY is missing." >&2
    exit 1
fi
if ! command -v sing-box >/dev/null 2>&1; then
    echo "Please install sing-box first." >&2
    exit 1
fi
TMP_DIR="$(mktemp -d)"
chmod 700 "$TMP_DIR"
trap 'rm -rf "$TMP_DIR"' EXIT
umask 077
for protocol in trojan vless tuic hysteria2; do
    if [[ "$protocol" == "trojan" ]]; then
        "$TEST_BINARY" --emit-config > "$TMP_DIR/$protocol.json"
    else
        "$TEST_BINARY" "--emit-config=$protocol" > "$TMP_DIR/$protocol.json"
    fi
    config_argument="--emit-config=$protocol"
    if [[ "$protocol" == "trojan" ]]; then config_argument="--emit-config=trojan-tcp"; fi
    "$TEST_BINARY" "$config_argument" --ipv4-only > "$TMP_DIR/$protocol-ipv4.json"
    if ! sing-box check -c "$TMP_DIR/$protocol-ipv4.json" >"$TMP_DIR/check-ipv4.log" 2>&1; then
        echo "FAIL: sing-box rejects IPv4 DNS compatibility config." >&2
        exit 1
    fi
    if sing-box check -c "$TMP_DIR/$protocol.json" >"$TMP_DIR/check.log" 2>&1; then
        echo "PASS: sing-box accepted offline $protocol configs with both DNS policies. No VPN started."
    else
        echo "FAIL: sing-box rejected offline $protocol demo config." >&2
        echo "Version: $(sing-box version | head -1)" >&2
        echo "Private check output suppressed; run sing-box check locally if needed." >&2
        exit 1
    fi
done
