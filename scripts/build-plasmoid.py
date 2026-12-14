#!/usr/bin/env python3
"""Build the portable QML-only widget archive; never includes the backend or user data."""
import argparse
import json
from pathlib import Path
import zipfile

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--output', type=Path)
args = parser.parse_args()
metadata = json.loads((root/'plasmoid/metadata.json').read_text())
version = metadata['KPlugin']['Version']
output = args.output or root/'dist'/f'grimhook-vpn-{version}.plasmoid'
output.parent.mkdir(parents=True, exist_ok=True)
entries = []
for file in sorted((root/'plasmoid').rglob('*')):
    if not file.is_file(): continue
    if file.is_symlink(): raise SystemExit('Refusing symlink in widget package')
    if file.suffix.lower() not in ('.qml', '.js', '.json', '.xml', '.svg', '.png', '.jpg'):
        raise SystemExit('Unexpected widget resource: '+str(file))
    data = file.read_bytes()
    if data.startswith(b'\x7fELF') or (file.suffix == '.qml' and b'import org.cachyvpn.controller' in data):
        raise SystemExit('Native code/custom QML plugin dependency found')
    entries.append((str(file.relative_to(root/'plasmoid')), data))
entries.append(('LICENSE', (root/'LICENSE').read_bytes()))
with zipfile.ZipFile(output, 'w', zipfile.ZIP_DEFLATED) as archive:
    for name, data in entries:
        info = zipfile.ZipInfo(name, date_time=(2026, 12, 14, 0, 0, 0))
        info.compress_type = zipfile.ZIP_DEFLATED
        info.external_attr = 0o100644 << 16
        archive.writestr(info, data)
print(output)
