#!/usr/bin/env python3
"""Real cores, synthetic credentials, loopback HTTPS only. Never creates a TUN.

No subscription/profile files are read. Core diagnostics stay in a private
temporary directory and are never echoed. No Internet endpoints are configured.
"""
import argparse
import http.server
import json
import os
from pathlib import Path
import re
import shutil
import signal
import socket
import ssl
import subprocess
import tempfile
import threading
import time


def port(udp=False):
    with socket.socket(type=socket.SOCK_DGRAM if udp else socket.SOCK_STREAM) as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def run(args):
    return subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                          timeout=15, check=True).stdout


class Endpoint(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(204)
        self.end_headers()

    def log_message(self, *_):
        pass


def case(protocol, args, folder, endpoint, certificate, key, ech=False):
    xray = protocol == "xhttp"
    binary = args.xray if xray else shutil.which("sing-box")
    if not binary or not shutil.which(binary):
        print(f"SKIP: {protocol}: core missing", flush=True)
        return None
    share_arg = "--emit-config=xray-proxy" if xray else (
        "--emit-config=trojan-tcp" if protocol == "trojan" else f"--emit-config={protocol}")
    client = json.loads(run([args.test_binary, share_arg, "--proxy"]))
    # All endpoints are IP literals; remove the unused public DNS/API config.
    client.pop("dns", None)
    client.pop("experimental", None)
    client.get("route", {}).pop("default_domain_resolver", None)
    proxy_port = port()
    core_port = port(protocol in ("tuic", "hysteria2"))
    client["inbounds"] = [client["inbounds"][-1 if xray else 0]]
    client["inbounds"][0]["port" if xray else "listen_port"] = proxy_port
    outbound = client["outbounds"][0]
    cert_text = certificate.read_text()
    server_tls = dict(enabled=True, certificate_path=str(certificate), key_path=str(key))
    if xray:
        outbound["settings"]["address"] = "127.0.0.1"
        outbound["settings"]["port"] = core_port
        outbound["streamSettings"]["tlsSettings"] = dict(
            serverName="localhost", allowInsecure=False,
            certificates=[dict(certificate=cert_text.splitlines(), usage="verify")])
        stream = dict(method="xhttp", security="tls", xhttpSettings=dict(path="/xhttp", mode="auto"),
                      tlsSettings=dict(certificates=[dict(certificateFile=str(certificate), keyFile=str(key))]))
        server = dict(log=dict(loglevel="warning"), inbounds=[dict(
            listen="127.0.0.1", port=core_port, protocol="vless",
            settings=dict(clients=[dict(id=outbound["settings"]["id"])], decryption="none"),
            streamSettings=stream)], outbounds=[dict(protocol="freedom", settings=dict(finalRules=[dict(action="allow", ip=["127.0.0.1/32"])]))])
    else:
        outbound["server"] = "127.0.0.1"
        outbound["server_port"] = core_port
        outbound["tls"]["server_name"] = "localhost"
        outbound["tls"]["certificate"] = [cert_text]
        outbound["tls"].pop("insecure", None)
        # Preserve fp/utls on QUIC + ECH to reproduce provider-shaped links.
        if ech:
            generated = run([binary, "generate", "ech-keypair", "public.example.test"]).decode()
            config = re.search(r"-----BEGIN ECH CONFIGS-----.*?-----END ECH CONFIGS-----", generated, re.S).group()
            keys = re.search(r"-----BEGIN ECH KEYS-----.*?-----END ECH KEYS-----", generated, re.S).group()
            outbound["tls"]["server_name"] = "inner.example.test"
            server_tls["ech"] = dict(enabled=True, key=[keys])
            outbound["tls"]["ech"] = dict(enabled=True, config=[config])
            # Provider-shaped fp is handled by the parser, not injected into
            # QUIC's TLS engine. Assert the generated outbound has no uTLS.
            if "utls" in outbound["tls"]:
                raise RuntimeError("QUIC must not use a TCP uTLS config")
        user = dict(password=outbound["password"]) if "password" in outbound else {}
        if protocol in ("tuic", "vless"):
            user["uuid"] = outbound["uuid"]
        inbound = dict(type=protocol, listen="127.0.0.1", listen_port=core_port, users=[user], tls=server_tls)
        if protocol == "trojan" and "transport" in outbound:
            inbound["transport"] = outbound["transport"]
        if protocol == "tuic":
            server_tls["alpn"] = ["h3"]
        if protocol == "hysteria2":
            # Test Salamander too; all credentials here are synthetic.
            inbound["obfs"] = outbound["obfs"] = dict(type="salamander", password="synthetic-obfs")
        server = dict(log=dict(level="warn"), inbounds=[inbound], outbounds=[dict(type="direct")])
    processes = []
    logs = []
    try:
        for name, config in [("server", server), ("client", client)]:
            path = folder / f"{protocol}-{ech}-{name}.json"
            path.write_text(json.dumps(config))
            path.chmod(0o600)
            log = open(path.with_suffix(".log"), "wb")
            logs.append(log)
            command = [binary, "run", "-config" if xray else "-c", str(path)]
            processes.append(subprocess.Popen(command, stdout=log, stderr=log, start_new_session=True))
            time.sleep(0.2)
        # Proxy must be listening before curl; all connections are loopback.
        deadline = time.monotonic() + 3
        while time.monotonic() < deadline:
            if any(p.poll() is not None for p in processes):
                raise RuntimeError("core startup failed")
            try:
                with socket.create_connection(("127.0.0.1", proxy_port), timeout=0.1):
                    break
            except OSError:
                time.sleep(0.05)
        result = run(["curl", "--silent", "--show-error", "--noproxy", "",
                      "--proxy", f"http://127.0.0.1:{proxy_port}", "--cacert", str(certificate),
                      "--connect-timeout", "3", "--max-time", "8", "--output", os.devnull,
                      "--write-out", "%{http_code}", f"https://127.0.0.1:{endpoint}/"])
        if result != b"204":
            raise RuntimeError("unexpected HTTPS result")
        print(f"PASS: {protocol}{' + ECH + fp' if ech else ''}: HTTPS via actual core on loopback", flush=True)
        return True
    except Exception as error:
        # Safe classification only. No raw core logs, request errors or config.
        hints = set()
        if os.environ.get("CACHYVPN_SYNTHETIC_DEBUG_DIR"):
            debug = Path(os.environ["CACHYVPN_SYNTHETIC_DEBUG_DIR"])
            debug.mkdir(mode=0o700, parents=True, exist_ok=True)
            for log in logs:
                log.flush()
                shutil.copyfile(log.name, debug / Path(log.name).name)
            if isinstance(error, subprocess.CalledProcessError):
                (debug / f"{protocol}-curl.log").write_bytes(error.stderr)
            (debug / f"{protocol}-exception").write_text(type(error).__name__)
        for log in logs:
            log.flush()
            data = Path(log.name).read_bytes().lower()
            for pattern, hint in [(b"utls", "uTLS"), (b"quic", "QUIC"), (b"ech", "ECH"),
                                  (b"certificate", "certificate"), (b"timeout", "timeout")]:
                if pattern in data:
                    hints.add(hint)
        print(f"FAIL: {protocol}{' + ECH + fp' if ech else ''}: local core/HTTPS test ({', '.join(sorted(hints)) or 'no classified diagnostic'})", flush=True)
        return False
    finally:
        for process in reversed(processes):
            if process.poll() is None:
                os.killpg(process.pid, signal.SIGTERM)
                try:
                    process.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    os.killpg(process.pid, signal.SIGKILL)
                    process.wait(timeout=2)
        for log in logs:
            log.close()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--test-binary", required=True)
    parser.add_argument("--engine", choices=("all", "singbox", "xray"), default="all")
    parser.add_argument("--xray", default=os.environ.get("XRAY_BIN", "xray"))
    args = parser.parse_args()
    if any(not shutil.which(tool) for tool in ("sing-box", "openssl", "curl")):
        print("SKIP: requires sing-box, openssl and curl")
        return 77
    with tempfile.TemporaryDirectory(prefix="cachyvpn-loopback-") as temp:
        folder = Path(temp)
        cert, key = folder / "cert.pem", folder / "key.pem"
        run(["openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1", "-nodes", "-keyout", str(key),
             "-out", str(cert), "-days", "1", "-subj", "/CN=localhost", "-addext",
             "subjectAltName=DNS:localhost,DNS:inner.example.test,DNS:public.example.test,IP:127.0.0.1"])
        server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Endpoint)
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(cert, key)
        server.socket = context.wrap_socket(server.socket, server_side=True)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            selected = os.environ.get("CACHYVPN_LOOPBACK_CASE", "")
            if selected not in ("", "vless", "trojan", "tuic", "hysteria2", "xhttp", "hysteria2-ech"):
                raise ValueError("unsupported loopback test case")
            results = [case(protocol, args, folder, server.server_port, cert, key)
                       for protocol in ("vless", "trojan", "tuic", "hysteria2", "xhttp")
                       if (not selected or selected == protocol) and
                          (args.engine == "all" or (protocol == "xhttp") == (args.engine == "xray"))]
            if args.engine != "xray" and (not selected or selected == "hysteria2-ech"):
                results.append(case("hysteria2", args, folder, server.server_port, cert, key, ech=True))
        finally:
            server.shutdown()
            server.server_close()
        return 77 if not results or all(result is None for result in results) else (1 if False in results else 0)


if __name__ == "__main__":
    raise SystemExit(main())
