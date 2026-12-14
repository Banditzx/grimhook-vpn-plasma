#!/usr/bin/env python3
"""Build source, backend and a widget pinned to that backend. Never installs them."""
import argparse
import gzip
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--output', type=Path, default=root/'dist/release')
args = parser.parse_args()
output = args.output.resolve(); output.mkdir(parents=True, exist_ok=True)
version = json.loads((root/'plasmoid/metadata.json').read_text())['KPlugin']['Version']
assert re.fullmatch(r'\d+\.\d+\.\d+', version)
source = output/f'grimhook-vpn-{version}-source.tar.gz'
skip = {'.git', 'build', 'dist', 'release', 'stage', 'branding', '__pycache__'}
with source.open('wb') as raw, gzip.GzipFile(fileobj=raw, mode='wb', filename='', mtime=0) as compressed, tarfile.open(fileobj=compressed, mode='w') as archive:
    for file in sorted(root.rglob('*')):
        if file == output or output in file.parents: continue
        rel = file.relative_to(root)
        if any(p in skip or p.startswith('build-') for p in rel.parts[:-1]): continue
        if str(rel) in ('packaging/arch/PKGBUILD', 'plasmoid/contents/installer/backend-release.json'): continue
        if file.suffix in ('.pyc', '.zst', '.gz', '.zip', '.plasmoid') or not file.is_file(): continue
        if file.is_symlink(): raise SystemExit('Refusing source symlink: '+str(rel))
        info = archive.gettarinfo(str(file), arcname=f'grimhook-vpn-{version}/'+str(rel))
        info.uid = info.gid = 0; info.uname = info.gname = 'root'; info.mtime = 0
        with file.open('rb') as stream: archive.addfile(info, stream)
recipe = (root/'packaging/arch/PKGBUILD').read_text()
assert f'pkgver={version}\n' in recipe
recipe = re.sub(r"sha256sums=\('[^']*'\)", "sha256sums=('"+hashlib.sha256(source.read_bytes()).hexdigest()+"')", recipe)
(output/'PKGBUILD').write_text(recipe)
with tempfile.TemporaryDirectory(prefix='grimhook-release-build-') as name:
    work = Path(name)
    shutil.copy2(source, work/source.name); (work/'PKGBUILD').write_text(recipe)
    subprocess.run(['makepkg', '--noconfirm', '--cleanbuild'], cwd=work, check=True)
    package = work/f'grimhook-vpn-backend-{version}-1-x86_64.pkg.tar.zst'
    shutil.copy2(package, output/package.name)
package = output/f'grimhook-vpn-backend-{version}-1-x86_64.pkg.tar.zst'
subprocess.run([sys.executable, str(root/'scripts/build-plasmoid.py'), '--backend-package', str(package),
    '--output', str(output/f'grimhook-vpn-{version}.plasmoid')], check=True)
(output/'INSTALL.txt').write_text(f'''Grimhook VPN {version}

OpenDesktop / KDE Store: upload grimhook-vpn-{version}.plasmoid in Plasma 6 Extensions.
The .plasmoid includes the graphical backend installer for CachyOS / Arch Linux x86_64.
Publish the matching backend package in the public GitHub Release tagged v{version}.
Keep its filename unchanged; the widget pins its SHA-256 and exact release URL.
Backend download will not work until the release is public and the asset is attached.
Offline installation: in the widget, choose Install from file and select the matching .pkg.tar.zst.
The installer requires Python 3, plasma5support, kdialog, Polkit and pacman.
It backs up legacy files/state, installs using pacman and restarts only cachyvpn.service.
It never imports bundled profiles or connects a VPN automatically.

Manual widget install:
kpackagetool6 --type Plasma/Applet --install ./grimhook-vpn-{version}.plasmoid
Manual widget update:
kpackagetool6 --type Plasma/Applet --upgrade ./grimhook-vpn-{version}.plasmoid
Manual backend installation (fresh/package-managed installs):
sudo pacman -U ./grimhook-vpn-backend-{version}-1-x86_64.pkg.tar.zst
sudo systemctl enable --now cachyvpn.service

For previously source-installed files, use the graphical installer instead of --overwrite.
Updates are explicit: update the widget, then use Update system backend in its Appearance settings.
The installer installs the backend version bundled with this widget; it does not track Git branches.
''')
(output/'SHA256SUMS').write_text(''.join(hashlib.sha256(p.read_bytes()).hexdigest()+'  '+p.name+'\n'
    for p in sorted(output.iterdir()) if p.is_file() and p.name!='SHA256SUMS'))
print('Release ready:', output)
