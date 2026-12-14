#!/usr/bin/env python3
"""Install the generated archive into private XDG data and render it without backend."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--source', required=True, type=Path)
    p.add_argument('--renderer', required=True)
    p.add_argument('--manager', required=True)
    p.add_argument('--bridge', required=True)
    args = p.parse_args()
    with tempfile.TemporaryDirectory(prefix='grimhook-package-') as name:
        base = Path(name)
        package = base/'widget.plasmoid'
        backend = base/'grimhook-vpn-backend-0.5.1-1-x86_64.pkg.tar.zst'
        backend.write_bytes(b'synthetic backend artifact; never installed')
        subprocess.run([sys.executable, str(args.source/'scripts/build-plasmoid.py'), '--backend-package', str(backend), '--output', str(package)], check=True)
        with zipfile.ZipFile(package) as archive:
            names = archive.namelist()
            assert 'metadata.json' in names and 'LICENSE' in names
            assert 'contents/installer/install-backend.py' in names
            manifest = json.loads(archive.read('contents/installer/backend-release.json'))
            assert manifest['sha256'] == hashlib.sha256(backend.read_bytes()).hexdigest()
            assert '/releases/download/v0.5.1/' in manifest['url']
            assert all(not n.startswith(('/', '../')) and '/..' not in n for n in names)
            assert not any(n.endswith(('.so','.dll','.exe','.pyc')) for n in names)
            for n in names:
                content = archive.read(n)
                assert not content.startswith(b'\x7fELF')
                if n.endswith('.qml'): assert b'import org.cachyvpn.controller' not in content
        env = os.environ.copy()
        env.update(XDG_DATA_HOME=str(base/'data'), XDG_CONFIG_HOME=str(base/'config'), XDG_CACHE_HOME=str(base/'cache'))
        def install(command):
            r = subprocess.run(['kpackagetool6','--type','Plasma/Applet', command, str(package)], env=env, capture_output=True, timeout=10)
            assert r.returncode == 0, 'kpackagetool6 rejected portable widget archive'
        install('--install')
        install('--upgrade')
        path = base/'data/plasma/plasmoids/org.cachyvpn.widget'
        metadata = json.loads((path/'metadata.json').read_text())
        assert metadata['KPlugin']['Name']=='Grimhook VPN'
        assert metadata['KPlugin']['Version']=='0.5.1'
        wrapper = base/'source'; wrapper.mkdir()
        (wrapper/'plasmoid').symlink_to(path, target_is_directory=True)
        r = subprocess.run([sys.executable, str(args.source/'tests/test_qml_runtime.py'), '--missing',
            '--renderer', args.renderer, '--manager', args.manager, '--bridge', args.bridge,
            '--source', str(wrapper), '--output', str(base/'screenshots')], env=env, timeout=12)
        assert r.returncode == 0, 'installed package cannot render without backend'
        print('PASS: standalone .plasmoid installs/upgrades via kpackagetool6 and renders without custom plugin or backend')


if __name__ == '__main__':
    main()
