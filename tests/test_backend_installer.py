#!/usr/bin/env python3
"""Offline installer checks. All privileged commands and root paths are replaced."""
import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch
import urllib.error
import urllib.request

SCRIPT = Path(__file__).resolve().parents[1]/'plasmoid/contents/installer/install-backend.py'
spec = importlib.util.spec_from_file_location('installer', SCRIPT)
i = importlib.util.module_from_spec(spec); spec.loader.exec_module(i)


def release(content=b'synthetic package'):
    version = '0.5.1'
    filename = f'grimhook-vpn-backend-{version}-1-x86_64.pkg.tar.zst'
    return dict(version=version, packageVersion=version+'-1', filename=filename,
        sha256=hashlib.sha256(content).hexdigest(),
        url=f'https://github.com/Banditzx/grimhook-vpn-plasma/releases/download/v{version}/{filename}')


class InstallerTests(unittest.TestCase):
    def test_manifest_rejects_changed_origin_and_hash(self):
        with tempfile.TemporaryDirectory() as name:
            path = Path(name)/'manifest.json'
            data = release(); path.write_text(json.dumps(data)); self.assertEqual(i.manifest(path), data)
            for key, value in [('url', 'https://evil.invalid/package'), ('sha256', 'not-a-hash'), ('filename', '../payload'), ('packageVersion', '9-1')]:
                bad = dict(data); bad[key] = value; path.write_text(json.dumps(bad))
                with self.assertRaises(i.InstallError): i.manifest(path)

    def test_hash_and_limits_reject_tampering(self):
        with tempfile.TemporaryDirectory() as name:
            path = Path(name)/'package'; path.write_bytes(b'synthetic package')
            i.verify(path, release())
            path.write_bytes(b'changed')
            with self.assertRaises(i.InstallError): i.verify(path, release())
            with patch.object(i, 'LIMIT', 1):
                with self.assertRaises(i.InstallError): i.verify(path, release(b'changed'))

    def test_redirect_origin(self):
        handler = i.ReleaseRedirect(); req = urllib.request.Request(release()['url'])
        for url in ['http://github.com/package', 'https://evil.invalid/package', 'https://github.com.evil.invalid/package', 'https://github.com:444/package', 'https://user@github.com/package']:
            with self.assertRaises(i.InstallError): handler.redirect_request(req, None, 302, '', {}, url)
        self.assertEqual(handler.redirect_request(req, None, 302, '', {}, 'https://release-assets.githubusercontent.com/package').full_url, 'https://release-assets.githubusercontent.com/package')

    def test_unpublished_release_is_clear_error(self):
        opener = unittest.mock.Mock()
        opener.open.side_effect = urllib.error.HTTPError(release()['url'], 404, '', {}, None)
        with patch.object(i.urllib.request, 'build_opener', return_value=opener), tempfile.TemporaryDirectory() as name:
            with self.assertRaisesRegex(i.InstallError, 'ещё не опубликован'): i.download(release(), Path(name)/'package')

    def test_cancel_before_network_or_root(self):
        with patch.object(Path, 'is_file', return_value=True), patch.object(i.os, 'geteuid', return_value=1000), patch.object(i, 'check_platform'), patch.object(i, 'manifest', return_value=release()), patch.object(i, 'run', return_value=subprocess.CompletedProcess([], 1, '', '')), patch.object(i, 'download') as download:
            with self.assertRaises(i.Cancelled): i.gui()
            download.assert_not_called()

    def test_failure_dialog_is_visible_after_popup_closes(self):
        with patch.object(i, 'run') as command:
            i.notify_result({'success': False, 'message': 'Release not published'})
            args = command.call_args.args[0]
            self.assertIn('--error', args)
            self.assertIn('Release not published', args)
            command.reset_mock()
            i.notify_result({'success': False, 'cancelled': True})
            command.assert_not_called()
            i.notify_result({'success': True, 'message': 'Installed'})
            self.assertIn('--passivepopup', command.call_args.args[0])

    def test_detached_worker_and_single_user_install(self):
        with tempfile.TemporaryDirectory() as name, patch.object(i, 'state_directory', return_value=Path(name)), patch.object(i.subprocess, 'Popen') as spawn:
            value = i.launch(True)
            self.assertTrue(value['running'])
            self.assertTrue(spawn.call_args.kwargs['start_new_session'])
            self.assertIn('--choose-file', spawn.call_args.args[0])
            self.assertEqual(len(spawn.call_args.kwargs['pass_fds']), 1)

    def simulate_install(self, fail=False, wrong_hash=False, conflicting_owner=False):
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)/'root'; root.mkdir()
            for directory in ['run/lock', 'var/tmp', 'usr/bin', 'var/lib/cachyvpn']:
                (root/directory).mkdir(parents=True, exist_ok=True)
            old = root/'usr/bin/cachyvpn-daemon'; old.write_bytes(b'old binary')
            profile = root/'var/lib/cachyvpn/profiles.json'; profile.write_text('private fixture state')
            package = Path(name)/'package'; package.write_bytes(b'synthetic package')
            metadata = release(); commands = []; installed = False
            if wrong_hash: metadata['sha256'] = '0'*64
            def fake_run(args, **kwargs):
                nonlocal installed
                commands.append(args)
                code = 0; out = ''
                if args[:2] == ['/usr/bin/bsdtar', '-tf']:
                    out = '.PKGINFO\nusr/bin/cachyvpn-daemon\nusr/bin/grimhook-vpn-client\nusr/share/dbus-1/services/org.grimhook.VpnClient1.service\n'
                elif args[:2] == ['/usr/bin/bsdtar', '-xOf']:
                    out = 'pkgname = grimhook-vpn-backend\npkgver = 0.5.1-1\narch = x86_64\n'
                elif args[:2] == ['/usr/bin/bsdtar', '-cpf']:
                    Path(args[2]).write_bytes(b'fixture backup')
                elif args[:2] == ['/usr/bin/pacman', '-Qoq']:
                    code = 0 if conflicting_owner else 1; out = 'some-other-package\n' if conflicting_owner else ''
                elif args[:2] == ['/usr/bin/pacman', '-U']:
                    self.assertFalse(old.exists())
                    if fail: code = 1
                    else: old.write_bytes(b'new binary'); installed = True
                elif args[:2] == ['/usr/bin/pacman', '-Q']:
                    code = 0 if installed else 1; out = 'grimhook-vpn-backend 0.5.1-1\n' if installed else ''
                return subprocess.CompletedProcess(args, code, out, 'synthetic failure' if code else '')
            original_open = i.os.open
            original_temp = i.tempfile.TemporaryDirectory
            def open_root(path, *args, **kwargs):
                if str(path) == '/run/grimhook-vpn-install.lock': path = root/str(path).lstrip('/')
                return original_open(path, *args, **kwargs)
            def paths(value):
                return root/str(value).lstrip('/') if str(value).startswith('/') and str(value) in ['/', '/var/backups/cachyvpn', '/var/lib/cachyvpn'] else Path(value)
            def private_temp(**kwargs):
                kwargs['dir'] = str(root/'var/tmp'); return original_temp(**kwargs)
            with patch.object(i, 'check_platform'), patch.object(i, 'run', side_effect=fake_run), patch.object(i, 'Path', side_effect=paths), patch.object(i.os, 'open', side_effect=open_root), patch.object(i.tempfile, 'TemporaryDirectory', side_effect=private_temp):
                if fail or wrong_hash or conflicting_owner:
                    with self.assertRaises(i.InstallError): i.install_package(package, metadata)
                else: i.install_package(package, metadata)
            self.assertEqual(profile.read_text(), 'private fixture state')
            self.assertEqual(old.read_bytes(), b'old binary' if fail or wrong_hash or conflicting_owner else b'new binary')
            if wrong_hash or conflicting_owner:
                self.assertFalse(any(c[:2]==['/usr/bin/systemctl', 'stop'] for c in commands))
                self.assertFalse(any(c[:2]==['/usr/bin/pacman', '-U'] for c in commands))
            else:
                backups = list((root/'var/backups/cachyvpn').glob('*/before-install.tar'))
                self.assertEqual(len(backups), 1)
                self.assertEqual(backups[0].stat().st_mode & 0o777, 0o600)
                if fail: self.assertTrue(any(c[:2]==['/usr/bin/systemctl','start'] for c in commands))

    def test_legacy_migration_and_profile_preservation(self): self.simulate_install()
    def test_failed_install_restores_legacy_files(self): self.simulate_install(fail=True)
    def test_root_rechecks_hash_before_mutation(self): self.simulate_install(wrong_hash=True)
    def test_foreign_package_not_overwritten(self): self.simulate_install(conflicting_owner=True)


if __name__ == '__main__': unittest.main()
