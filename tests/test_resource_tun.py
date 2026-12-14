#!/usr/bin/env python3
"""Opt-in Linux TUN smoke. Unshared network/mount namespaces, no Internet uplink.

Does not install anything or connect real profiles. Always compare host state.
Not in default ctest: Linux systems may disable unprivileged user namespaces.
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile


def child(base, binary):
    assert os.environ.get('CACHYVPN_PARENT_NETNS') and os.readlink('/proc/self/ns/net') != os.environ['CACHYVPN_PARENT_NETNS']
    def run(args): subprocess.run(args, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    run(['mount', '--make-rprivate', '/'])
    (base/'empty').mkdir()
    (base/'resolv.conf').write_text('nameserver 1.1.1.1\noptions timeout:1 attempts:1\n')
    (base/'nsswitch.conf').write_text(re.sub(r'(?m)^hosts:.*$', 'hosts: files dns', Path('/etc/nsswitch.conf').read_text()))
    for name in ['resolv.conf', 'nsswitch.conf']: run(['mount', '--bind', str(base/name), '/etc/'+name])
    # Unix sockets in /run would otherwise still reach the host's daemons.
    for name in ['/run/dbus', '/run/systemd/resolve']:
        if Path(name).exists(): run(['mount', '--bind', str(base/'empty'), name])
    os.environ['DBUS_SYSTEM_BUS_ADDRESS'] = 'unix:path=/tmp/no-host-dbus'
    run(['ip', 'link', 'set', 'lo', 'up'])
    run(['ip', 'link', 'add', 'stub0', 'type', 'dummy'])
    run(['ip', 'addr', 'add', '10.200.0.1/24', 'dev', 'stub0'])
    run(['ip', 'link', 'set', 'stub0', 'up'])
    run(['ip', 'route', 'add', 'default', 'dev', 'stub0'])
    # stub0 has no peer or host connection. Only loopback fixtures are reachable.
    os.execv(sys.executable, [sys.executable, str(Path(__file__).with_name('test_resource_routing.py')),
                             '--test-binary', str(binary), '--tun-smoke'])


def snapshot():
    result = {}
    for args in [['ip', 'rule', 'show'], ['ip', '-6', 'rule', 'show'],
                 ['ip', 'route', 'show', 'table', 'all'], ['ip', '-6', 'route', 'show', 'table', 'all'],
                 ['resolvectl', 'dns']]:
        if not shutil.which(args[0]): continue
        r = subprocess.run(args, capture_output=True, text=True, timeout=5)
        result[' '.join(args)] = re.sub(r'expires \d+sec', 'expires <timer>', r.stdout)
    result['resolv.conf'] = Path('/etc/resolv.conf').read_bytes()
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--test-binary', required=True, type=Path)
    parser.add_argument('--child', type=Path, help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.child:
        child(args.child, args.test_binary.resolve())
    if sys.platform != 'linux' or any(not shutil.which(x) for x in ['unshare', 'ip', 'mount', 'sing-box', 'curl', 'openssl']):
        print('SKIP: Linux, user namespaces and local test dependencies required'); return 77
    before = snapshot()
    with tempfile.TemporaryDirectory(prefix='cachyvpn-isolated-tun-') as name:
        env = os.environ.copy()
        env['CACHYVPN_PARENT_NETNS'] = os.readlink('/proc/self/ns/net')
        env['CACHYVPN_ROUTING_CASE'] = 'trojan'
        try:
            r = subprocess.run(['unshare', '--user', '--map-root-user', '--net', '--mount', sys.executable,
                str(Path(__file__).resolve()), '--child', name, '--test-binary', str(args.test_binary.resolve())],
                env=env, timeout=30)
            code = r.returncode
        finally:
            after = snapshot()
            unchanged = {key: value == after[key] for key, value in before.items()}
            print('HOST NETWORK UNCHANGED:', json.dumps(unchanged), flush=True)
            assert all(unchanged.values()), 'Host network changed during isolated test'
    return code


if __name__ == '__main__':
    raise SystemExit(main())
