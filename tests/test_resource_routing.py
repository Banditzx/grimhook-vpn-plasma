#!/usr/bin/env python3
"""Actual core split-routing tests. Synthetic identities and loopback only. TUN smoke requires a separate network namespace."""
import argparse
import ipaddress
import json
import os
from pathlib import Path
import select
import shutil
import signal
import socket
import socketserver
import ssl
import struct
import subprocess
import tempfile
import threading
import time
import http.server
from test_core_loopback import port, run, Endpoint


def receive(sock, size):
    data = b''
    while len(data) < size:
        part = sock.recv(size - len(data))
        if not part:
            raise EOFError()
        data += part
    return data


class Relay(socketserver.BaseRequestHandler):
    def handle(self):
        try:
            sock = self.request
            version, count = receive(sock, 2)
            if version != 5: return
            receive(sock, count); sock.sendall(b'\x05\x00')
            version, command, _, kind = receive(sock, 4)
            if version != 5 or command != 1: return
            if kind == 1: host = socket.inet_ntop(socket.AF_INET, receive(sock, 4))
            elif kind == 4: host = socket.inet_ntop(socket.AF_INET6, receive(sock, 16))
            elif kind == 3: host = receive(sock, receive(sock, 1)[0]).decode()
            else: return
            destination = struct.unpack('!H', receive(sock, 2))[0]
            # This fixture never resolves or connects to an Internet address.
            if host.endswith('.example.test'):
                host = '127.0.0.1'
            if not ipaddress.ip_address(host).is_loopback: return
            self.server.hits += 1
            with socket.create_connection(('127.0.0.1', destination), timeout=3) as upstream:
                sock.sendall(b'\x05\x00\x00\x01\x7f\x00\x00\x01\x00\x00')
                while True:
                    ready, _, _ = select.select([sock, upstream], [], [], 4)
                    if not ready: return
                    for source in ready:
                        data = source.recv(65536)
                        if not data: return
                        (upstream if source is sock else sock).sendall(data)
        except (OSError, EOFError, ValueError):
            pass


def dns_answer(query):
    i = 12
    while query[i]: i += query[i] + 1
    end = i + 5
    kind = struct.unpack('!H', query[i + 1:i + 3])[0]
    answer = b'\xc0\x0c\x00\x01\x00\x01' + struct.pack('!IH', 1, 4) + socket.inet_aton('127.0.0.1') if kind == 1 else b''
    return query[:2] + b'\x81\x80' + struct.pack('!HHHH', 1, bool(answer), 0, 0) + query[12:end] + answer


class DNSTCP(socketserver.BaseRequestHandler):
    def handle(self):
        try:
            size = struct.unpack('!H', receive(self.request, 2))[0]
            answer = dns_answer(receive(self.request, size))
            self.request.sendall(struct.pack('!H', len(answer)) + answer)
        except (OSError, EOFError, IndexError): pass


class DNSUDP(socketserver.BaseRequestHandler):
    def handle(self):
        try: self.request[1].sendto(dns_answer(self.request[0]), self.client_address)
        except (OSError, IndexError): pass


class TCPServer(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


def query_dns(number, name, kind=1, host="127.0.0.1"):
    packet = b'\x5a\xa5\x01\x00\x00\x01\x00\x00\x00\x00\x00\x00'
    packet += b''.join(bytes([len(part)]) + part.encode() for part in name.split('.')) + b'\x00' + struct.pack('!HH', kind, 1)
    with socket.socket(type=socket.SOCK_DGRAM) as sock:
        sock.settimeout(3); sock.sendto(packet, (host, number)); response = sock.recv(2048)
    assert response[:2] == b'\x5a\xa5'
    # The fixture and core reply with a single A answer at the end.
    assert struct.unpack('!H', response[6:8])[0] > 0
    return socket.inet_ntoa(response[-4:]) if kind == 1 else socket.inet_ntop(socket.AF_INET6, response[-16:])


def case(protocol, args, folder, endpoint, cert, key, relay, dns):
    xray = protocol == 'xhttp'
    binary = args.xray if xray else shutil.which('sing-box')
    if not binary or not shutil.which(binary): return None
    emit = '--emit-config=xray-proxy' if xray else '--emit-config=trojan-tcp' if protocol == 'trojan' else '--emit-config=' + protocol
    client = json.loads(run([args.test_binary, emit, *([] if args.tun_smoke else ['--proxy']), '--routing-selected', '--ipv4-only']))
    client.pop('experimental', None)
    proxy, core, dns_in = port(), port(protocol in ('tuic', 'hysteria2')), port(True)
    health = port()
    outbound = next(o for o in client['outbounds'] if o.get('tag') == 'proxy')
    cert_text = cert.read_text()
    if xray:
        client['inbounds'] = [client['inbounds'][-1]]
        client['inbounds'][0]['port'] = proxy
        client['inbounds'].append(dict(tag='dns-test', listen='127.0.0.1', port=dns_in,
            protocol='dokodemo-door', settings=dict(address='127.0.0.1', port=53, network='tcp,udp')))
        client['routing']['rules'].insert(0, dict(type='field', inboundTag=['dns-test'], outboundTag='routing-dns-out'))
        client['dns']['servers'][-1] = dict(address='127.0.0.1', port=dns)
        outbound['settings']['address'], outbound['settings']['port'] = '127.0.0.1', core
        outbound['streamSettings']['tlsSettings'] = dict(serverName='localhost', allowInsecure=False,
            certificates=[dict(certificate=cert_text.splitlines(), usage='verify')])
        stream = dict(network='xhttp', security='tls', xhttpSettings=dict(path='/xhttp', mode='auto'),
            tlsSettings=dict(certificates=[dict(certificateFile=str(cert), keyFile=str(key))]))
        server = dict(log=dict(loglevel='warning'), inbounds=[dict(listen='127.0.0.1', port=core, protocol='vless',
            settings=dict(clients=[dict(id=outbound['settings']['id'])], decryption='none'), streamSettings=stream)],
            outbounds=[dict(protocol='socks', settings=dict(servers=[dict(address='127.0.0.1', port=relay.server_address[1])]))])
    else:
        if args.tun_smoke:
            client['route']['auto_detect_interface'] = False
            for ob in client['outbounds']: ob['bind_interface'] = 'lo'
        else:
            client['inbounds'][0]['listen_port'] = proxy
        client['inbounds'][1]['listen_port'] = health
        client['inbounds'].append(dict(type='direct', tag='dns-test', listen='127.0.0.1', listen_port=dns_in))
        client['route']['rules'].insert(0, dict(inbound=['dns-test'], action='hijack-dns'))
        client['dns']['servers'] = [s for s in client['dns']['servers'] if s['tag'] != 'bootstrap']
        for server_dns in client['dns']['servers']:
            if server_dns['tag'] in ('remote', 'direct-dns'):
                tag = server_dns['tag']
                server_dns.clear(); server_dns.update(type='tcp', tag=tag, server='127.0.0.1', server_port=dns)
                if server_dns['tag'] == 'remote': server_dns['detour'] = 'proxy'
                elif args.tun_smoke: server_dns['bind_interface'] = 'lo'
        outbound['server'], outbound['server_port'] = '127.0.0.1', core
        outbound['tls'].update(server_name='localhost', certificate=[cert_text])
        tls = dict(enabled=True, certificate_path=str(cert), key_path=str(key))
        user = dict(password=outbound['password']) if 'password' in outbound else {}
        if protocol in ('tuic', 'vless'): user['uuid'] = outbound['uuid']
        if protocol == 'tuic': tls['alpn'] = ['h3']
        inbound = dict(type=protocol, listen='127.0.0.1', listen_port=core, users=[user], tls=tls)
        server = dict(log=dict(level='warn'), inbounds=[inbound], outbounds=[dict(type='socks', server='127.0.0.1', server_port=relay.server_address[1], version='5')])
    processes, logs = [], []
    try:
        for name, config in [('server', server), ('client', client)]:
            f = folder / f'{protocol}-{name}.json'; f.write_text(json.dumps(config))
            log = f.with_suffix('.log').open('wb'); logs.append(log)
            processes.append(subprocess.Popen([binary, 'run', '-config' if xray else '-c', str(f)], stdout=log, stderr=log, start_new_session=True))
            time.sleep(.25)
        assert all(p.poll() is None for p in processes), 'core startup'
        resolver_host, resolver_port = ('1.1.1.1', 53) if args.tun_smoke else ('127.0.0.1', dns_in)
        def resolve(name): return query_dns(resolver_port, name, host=resolver_host)
        fake = resolve('selected.example.test')
        assert ipaddress.ip_address(fake) in ipaddress.ip_network('198.18.0.0/15'), 'selected DNS must return FakeIP'
        assert ipaddress.ip_address(resolve('SeLeCtEd.ExAmPlE.TeSt')) in ipaddress.ip_network('198.18.0.0/15'), 'case-insensitive DNS rule'
        assert resolve('direct.example.test') == '127.0.0.1', 'unselected DNS must stay real/direct'
        assert resolve('disabled.example.test') == '127.0.0.1', 'disabled domain must stay direct'

        def request(host, expected_proxy, address=None, should_work=True, ingress=None):
            before = relay.hits
            flags = ['--connect-to', f'{host}:{endpoint}:{address}:{endpoint}'] if address else []
            proxy_flags = ['--noproxy', '*'] if args.tun_smoke and not ingress else ['--noproxy', '', '--proxy', f'http://127.0.0.1:{ingress or proxy}']
            r = subprocess.run(['curl', '--silent', '--show-error', *proxy_flags,
                '--cacert', str(cert), '--connect-timeout', '2', '--max-time', '4', '--output', os.devnull,
                '--write-out', '%{http_code}', *flags, f'https://{host}:{endpoint}/'], capture_output=True, timeout=6)
            assert (r.returncode == 0 and r.stdout == b'204') == should_work, 'HTTPS result'
            assert (relay.hits > before) == expected_proxy, 'wrong outbound'
        request('direct.example.test', False)
        if not xray: request('direct.example.test', True, ingress=health)
        request('selected.example.test', True)
        request('sub.selected.example.test', True)
        request('evilselected.example.test', False)
        request('disabled.example.test', False)
        request('selected.example.test', True, fake)
        fake6 = query_dns(resolver_port, 'selected.example.test', kind=28, host=resolver_host)
        assert ipaddress.ip_address(fake6) in ipaddress.ip_network('2001:2::/48'), 'selected IPv6 FakeIP'
        request('selected.example.test', True, '[' + fake6 + ']')
        if not args.tun_smoke:  # Kernel loopback routes are intentionally not intercepted by TUN.
            request('direct.example.test', True, '127.0.0.2')
            request('direct.example.test', True, '[::1]')
        # Proxy outage must not silently retry a selected request via direct.
        os.killpg(processes[0].pid, signal.SIGTERM); processes[0].wait(timeout=3)
        request('selected.example.test', False, should_work=False)
        if not xray: request('direct.example.test', False, should_work=False, ingress=health)
        request('direct.example.test', False)
        print(f'PASS: {protocol}{" TUN" if args.tun_smoke else ""}: selected/subdomains/FakeIP/IPv4/IPv6 via VPN; shared-IP/unselected/disabled direct; no fallback', flush=True)
        return True
    except Exception as error:
        if os.environ.get('CACHYVPN_SYNTHETIC_DEBUG_DIR'):
            target = Path(os.environ['CACHYVPN_SYNTHETIC_DEBUG_DIR']); target.mkdir(parents=True, exist_ok=True)
            for log in logs:
                log.flush(); shutil.copyfile(log.name, target / Path(log.name).name)
            (target / (protocol + '-failure.txt')).write_text(str(error))
        print(f'FAIL: {protocol}: split-routing loopback ({type(error).__name__}: {error})', flush=True)
        return False
    finally:
        for process in reversed(processes):
            if process.poll() is None:
                os.killpg(process.pid, signal.SIGTERM)
                try: process.wait(timeout=2)
                except subprocess.TimeoutExpired: os.killpg(process.pid, signal.SIGKILL); process.wait(timeout=2)
        for log in logs: log.close()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--test-binary', required=True)
    parser.add_argument('--xray', default='xray')
    parser.add_argument('--tun-smoke', action='store_true', help='Reserved for the isolated network-namespace harness')
    args = parser.parse_args()
    if args.tun_smoke:
        assert os.environ.get('CACHYVPN_PARENT_NETNS') and os.readlink('/proc/self/ns/net') != os.environ['CACHYVPN_PARENT_NETNS'], 'TUN test requires an isolated network namespace'
        assert os.environ.get('CACHYVPN_ROUTING_CASE') == 'trojan', 'isolated TUN smoke uses one transport only'
    with tempfile.TemporaryDirectory(prefix='cachyvpn-resource-routing-') as name:
        folder = Path(name); cert, key = folder/'cert.pem', folder/'key.pem'
        run(['openssl', 'req', '-x509', '-newkey', 'ec', '-pkeyopt', 'ec_paramgen_curve:prime256v1', '-nodes',
            '-keyout', str(key), '-out', str(cert), '-days', '1', '-subj', '/CN=localhost', '-addext',
            'subjectAltName=DNS:localhost,DNS:selected.example.test,DNS:sub.selected.example.test,DNS:direct.example.test,DNS:disabled.example.test,DNS:evilselected.example.test'])
        endpoint = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Endpoint)
        tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); tls.load_cert_chain(cert, key)
        endpoint.socket = tls.wrap_socket(endpoint.socket, server_side=True)
        relay = TCPServer(('127.0.0.1', 0), Relay); relay.hits = 0
        dns = TCPServer(('127.0.0.1', 0), DNSTCP)
        udp = socketserver.ThreadingUDPServer(('127.0.0.1', dns.server_address[1]), DNSUDP)
        services = [endpoint, relay, dns, udp]
        for service in services: threading.Thread(target=service.serve_forever, daemon=True).start()
        try:
            selected = os.environ.get('CACHYVPN_ROUTING_CASE')
            results = [case(p, args, folder, endpoint.server_port, cert, key, relay, dns.server_address[1])
                for p in ['trojan', 'vless', 'tuic', 'hysteria2', 'xhttp'] if not selected or p == selected]
            return 1 if False in results else 0
        finally:
            for service in services: service.shutdown(); service.server_close()


if __name__ == '__main__':
    raise SystemExit(main())
