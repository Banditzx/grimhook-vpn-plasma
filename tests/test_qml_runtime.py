#!/usr/bin/env python3
"""Run inside dbus-run-session. Uses synthetic fixtures and private KDE config."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--renderer", required=True)
    parser.add_argument("--manager", required=True)
    parser.add_argument("--bridge", required=True)
    parser.add_argument("--missing", action="store_true")
    parser.add_argument("--source", required=True)
    parser.add_argument("--output", required=True)
    parser.add_argument("--editor-only", action="store_true")
    args = parser.parse_args()
    if not os.environ.get("DBUS_SESSION_BUS_ADDRESS"):
        return 2
    output = Path(args.output)
    output.mkdir(parents=True, exist_ok=True)
    source = Path(args.source)
    with tempfile.TemporaryDirectory(prefix="cachyvpn-ui-") as temp:
        base = Path(temp)
        # Deliberately shadow the legacy module with an unusable plugin.
        plugin = base / "qml/org/cachyvpn/controller"
        plugin.mkdir(parents=True)
        (plugin / "qmldir").write_text("module org.cachyvpn.controller\nplugin deliberately_missing\n")
        profiles = []
        for i, protocol in enumerate(("vless", "trojan", "tuic", "hysteria2")):
            profiles.append(dict(id=f"synthetic-{i}", name=f"Synthetic {protocol.upper()} server",
                type=protocol, engine="singbox", server="vpn.example.org", port=443,
                outbound=dict(type=protocol, tag="proxy", server="vpn.example.org", server_port=443),
                warnings=["QUIC использует штатный TLS sing-box; параметр fp/uTLS не применяется."] if protocol == "hysteria2" else []))
        (base / "profiles.json").write_text(json.dumps(profiles))
        (base / "settings.json").write_text(json.dumps({"useTun": True, "routing": {"mode": "selected", "rules": [
            {"address": "selected.example.test", "comment": "Выбранный ресурс", "enabled": True},
            {"address": "192.0.2.0/24", "comment": "Подсеть", "enabled": False}]}}))
        (base / "fake-auth").write_text("#!/bin/sh\nexit 0\n")
        (base / "fake-auth").chmod(0o700)
        (base / "fake-core").write_text("#!/usr/bin/python3\nimport sys,time\nif 'check' in sys.argv: sys.exit(0)\ntime.sleep(30)\n")
        (base / "fake-core").chmod(0o700)
        env = os.environ.copy()
        env.update(DBUS_SYSTEM_BUS_ADDRESS=env["DBUS_SESSION_BUS_ADDRESS"],
            CACHYVPN_UI_FIXTURE="1", QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software",
            QT_QPA_PLATFORMTHEME="kde", QT_FORCE_STDERR_LOGGING="1", XDG_SESSION_TYPE="x11",
            WAYLAND_DISPLAY="", QML_IMPORT_PATH=str(base / "qml"), XDG_CACHE_HOME=str(base / "cache"),
            XDG_RUNTIME_DIR=str(base / "runtime"))
        (base / "runtime").mkdir(mode=0o700)
        server = None
        companion = None
        if not args.missing:
            server = subprocess.Popen([args.manager, "--serve", str(base)], env=env,
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        def dbus(method, *arguments):
            return subprocess.run(["qdbus6", "--system", "org.cachyvpn.Manager1", "/org/cachyvpn/Manager1",
                "org.cachyvpn.Manager1." + method, *arguments], env=env,
                stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=3)
        if args.editor_only:
            env["CACHYVPN_UI_EDITOR_CHECK"] = "1"
        failures = 0
        try:
            for _ in range(25):
                if args.missing or dbus("StatusJson").returncode == 0:
                    break
                time.sleep(0.05)
            else:
                print("FAIL: synthetic D-Bus service unavailable"); return 1
            if not args.missing:
                companion = subprocess.Popen([args.bridge], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                for _ in range(40):
                    request = subprocess.run(["qdbus6", "--session", "org.grimhook.VpnClient1", "/org/grimhook/VpnClient1",
                        "org.grimhook.VpnClient1.SnapshotJson"], env=env, capture_output=True)
                    try:
                        if request.returncode == 0 and json.loads(request.stdout).get("available"): break
                    except (ValueError, KeyError): pass
                    time.sleep(.05)
                else:
                    print("FAIL: per-user companion did not become ready"); return 1
            for theme in ("Light", "Dark"):
                config = base / theme.lower()
                config.mkdir()
                shutil.copyfile(f"/usr/share/color-schemes/Breeze{theme}.colors", config / "kdeglobals")
                env["XDG_CONFIG_HOME"] = str(config)
                if args.editor_only:
                    policy = {"mode": "selected", "rules": [
                        {"address": "selected.example.test", "comment": "Fixture", "enabled": True},
                        {"address": "192.0.2.0/24", "comment": "Fixture", "enabled": False}]}
                    if dbus("SetRoutingPolicy", json.dumps(policy)).returncode:
                        print("FAIL: routing editor fixture setup"); return 1
                for page in (("main",) if args.missing else ("configNetwork.qml",) if args.editor_only else ("main", "active", "configServers.qml", "configSubscriptions.qml", "configAppearance.qml", "configNetwork.qml")):
                    if page == "active":
                        if dbus("Activate", "synthetic-0").returncode:
                            failures += 1; continue
                        time.sleep(0.1)
                    destination = output / f"{theme.lower()}-{page.replace('.qml', '')}.png"
                    command = [args.renderer, str(source / "plasmoid"), str(destination)]
                    if page not in ("main", "active"):
                        command.append(page)
                    result = subprocess.run(command, env=env, stdout=subprocess.PIPE,
                                            stderr=subprocess.PIPE, timeout=8)
                    passed = result.returncode == 0
                    print(f"{'PASS' if passed else 'FAIL'}: QML {theme} {page}", flush=True)
                    if not passed:
                        # Fixture only; renderer prints project QML errors, no node credentials.
                        print(result.stderr.decode(errors="replace")[:2000], flush=True)
                        failures += 1
                    if page == "active":
                        dbus("Deactivate")
            return 1 if failures else 0
        finally:
            if server:
                dbus("Deactivate")
                server.kill()
                server.wait(timeout=3)
            if companion:
                companion.terminate()
                companion.wait(timeout=3)


if __name__ == "__main__":
    raise SystemExit(main())
