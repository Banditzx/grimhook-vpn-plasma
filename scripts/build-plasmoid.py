#!/usr/bin/env python3
"""Build the portable widget archive (QML and a Python installer); never includes the backend or user data."""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--output', type=Path)
parser.add_argument('--backend-package', type=Path, help='Pin this verified backend binary in the installable widget')
args = parser.parse_args()
metadata = json.loads((root/'plasmoid/metadata.json').read_text())
version = metadata['KPlugin']['Version']
output = args.output or root/'dist'/f'grimhook-vpn-{version}.plasmoid'
output.parent.mkdir(parents=True, exist_ok=True)
entries = []
for file in sorted((root/'plasmoid').rglob('*')):
    if '__pycache__' in file.parts or file.name == 'backend-release.json': continue
    if not file.is_file(): continue
    if file.is_symlink(): raise SystemExit('Refusing symlink in widget package')
    if file.suffix.lower() not in ('.qml', '.js', '.json', '.xml', '.svg', '.png', '.jpg', '.py'):
        raise SystemExit('Unexpected widget resource: '+str(file))
    data = file.read_bytes()
    if data.startswith(b'\x7fELF') or (file.suffix == '.qml' and b'import org.cachyvpn.controller' in data):
        raise SystemExit('Native code/custom QML plugin dependency found')
    entries.append((str(file.relative_to(root/'plasmoid')), data))
if args.backend_package:
    package = args.backend_package
    expected = f'grimhook-vpn-backend-{version}-1-x86_64.pkg.tar.zst'
    if package.name != expected: raise SystemExit('Backend package must match widget version: '+expected)
    manifest = dict(version=version, packageVersion=version+'-1', filename=expected,
        sha256=hashlib.sha256(package.read_bytes()).hexdigest(),
        url=f'https://github.com/Banditzx/grimhook-vpn-plasma/releases/download/v{version}/{expected}')
    entries.append(('contents/installer/backend-release.json', json.dumps(manifest, indent=2).encode()))
entries.append(('LICENSE' , (root/'LICENSE').read_bytes()))
with zipfile.ZipFile(output, 'w', zipfile.ZIP_DEFLATED) as archive:
    for name, data in entries:
        info = zipfile.ZipInfo(name, date_time=(2026, 12, 14, 0, 0, 0))
        info.compress_type = zipfile.ZIP_DEFLATED
        info.external_attr = 0o100644 << 16
        archive.writestr(info, data)
print(output)
