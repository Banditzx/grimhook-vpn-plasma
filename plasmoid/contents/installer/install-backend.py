#!/usr/bin/env python3
"""User-initiated, pinned-release installer. No network or installation on import."""
import argparse
import fcntl
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import stat
import signal
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request

LIMIT = 64 * 1024 * 1024
REPOSITORY = 'Banditzx/grimhook-vpn-plasma'
PACKAGE = 'grimhook-vpn-backend'
MANIFEST = Path(__file__).with_name('backend-release.json')

class InstallError(Exception):
    pass

class Cancelled(Exception):
    pass


def run(args, **kwargs):
    return subprocess.run(args, capture_output=True, text=True, timeout=kwargs.pop('timeout', 120), **kwargs)


def manifest(path=MANIFEST):
    try:
        data = json.loads(path.read_text())
        version = data['version']
        assert re.fullmatch(r'\d+\.\d+\.\d+', version)
        assert data['packageVersion'] == version + '-1'
        assert data['filename'] == f'{PACKAGE}-{version}-1-x86_64.pkg.tar.zst'
        assert re.fullmatch(r'[0-9a-f]{64}', data['sha256'])
        expected = f'https://github.com/{REPOSITORY}/releases/download/v{version}/{data["filename"]}'
        assert data['url'] == expected
        return data
    except (OSError, ValueError, KeyError, TypeError, AssertionError):
        raise InstallError('В этой сборке нет проверенных данных установочного пакета. Скачай опубликованный .plasmoid релиза.') from None


def check_platform():
    values = {}
    try:
        for line in Path('/etc/os-release').read_text().splitlines():
            if '=' in line:
                key, value = line.split('=', 1); values[key] = value.strip('"\'')
    except OSError:
        pass
    if platform.machine() != 'x86_64' or not ({values.get('ID', ''), *values.get('ID_LIKE', '').split()} & {'arch', 'cachyos'}):
        raise InstallError('Автоустановка доступна для CachyOS / Arch Linux x86_64. Для этой системы используй инструкцию сборки.')
    for program in ('/usr/bin/pacman', '/usr/bin/bsdtar', '/usr/bin/systemctl'):
        if not Path(program).is_file():
            raise InstallError('Не найдены системные средства установки Arch Linux.')


def verify(path, data):
    digest = hashlib.sha256()
    size = 0
    try:
        with path.open('rb') as stream:
            if not stat.S_ISREG(os.fstat(stream.fileno()).st_mode):
                raise InstallError('Нужен обычный файл пакета.')
            while block := stream.read(1024 * 1024):
                size += len(block)
                if size > LIMIT: raise InstallError('Пакет превышает допустимый размер.')
                digest.update(block)
    except OSError:
        raise InstallError('Не удалось прочитать установочный пакет.') from None
    if digest.hexdigest() != data['sha256']:
        raise InstallError('Контрольная сумма не совпала. Установка отменена; скачай пакет той же версии, что и виджет.')


class ReleaseRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        url = urllib.parse.urlsplit(newurl)
        if url.scheme != 'https' or url.hostname not in {'github.com', 'release-assets.githubusercontent.com', 'objects.githubusercontent.com'} or url.username or url.password or url.port not in (None, 443):
            raise InstallError('Сервер перенаправил загрузку за пределы GitHub Releases.')
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def download(data, dest):
    opener = urllib.request.build_opener(ReleaseRedirect())
    try:
        request = urllib.request.Request(data['url'], headers={'User-Agent': 'Grimhook-VPN-installer', 'Accept-Encoding': 'identity'})
        started = time.monotonic()
        with opener.open(request, timeout=20) as response, dest.open('xb') as stream:
            size = 0
            while block := response.read(256 * 1024):
                size += len(block)
                if size > LIMIT or time.monotonic() - started > 120:
                    raise InstallError('Превышен размер пакета или время загрузки.')
                stream.write(block)
    except urllib.error.HTTPError as error:
        if error.code == 404:
            raise InstallError('Пакет этой версии ещё не опубликован в GitHub Releases. Используй «Установить из файла» или дождись публикации релиза.') from None
        raise InstallError('GitHub не отдал пакет. Повтори загрузку позже.') from None
    except (urllib.error.URLError, TimeoutError, OSError):
        raise InstallError('Не удалось скачать пакет. Проверь соединение или выбери локальный файл.') from None
    verify(dest, data)


def package_files(path, data):
    listing = run(['/usr/bin/bsdtar', '-tf', str(path)])
    info = run(['/usr/bin/bsdtar', '-xOf', str(path), '.PKGINFO'])
    if listing.returncode or info.returncode:
        raise InstallError('Не удалось прочитать пакет Arch Linux.')
    fields = {}
    for line in info.stdout.splitlines():
        if ' = ' in line:
            key, value = line.split(' = ', 1); fields[key] = value
    if fields.get('pkgname') != PACKAGE or fields.get('pkgver') != data['packageVersion'] or fields.get('arch') != 'x86_64':
        raise InstallError('Имя, версия или архитектура пакета не соответствует релизу.')
    files = []
    for name in listing.stdout.splitlines():
        if name in {'.PKGINFO', '.BUILDINFO', '.MTREE', '.INSTALL'} or name.endswith('/'):
            continue
        path = Path(name)
        if path.is_absolute() or '..' in path.parts or not name.startswith('usr/'):
            raise InstallError('Пакет содержит недопустимый путь.')
        files.append(name)
    required = {'usr/bin/cachyvpn-daemon', 'usr/bin/grimhook-vpn-client',
                'usr/share/dbus-1/services/org.grimhook.VpnClient1.service'}
    if not required.issubset(files): raise InstallError('Пакет системной части неполон.')
    return files


def install_package(package, data):
    """Called only after pkexec authorization. Never downloads or modifies profiles."""
    check_platform()
    lockfd = os.open('/run/grimhook-vpn-install.lock', os.O_CREAT | os.O_RDWR | os.O_NOFOLLOW, 0o600)
    with os.fdopen(lockfd, 'w') as lock:
        try: fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError: raise InstallError('Другая установка уже выполняется.') from None
        with tempfile.TemporaryDirectory(prefix='grimhook-backend-', dir='/var/tmp') as temp:
            # Copy into a root-only directory, then verify again to close file-swap races.
            staged = Path(temp)/data['filename']
            with package.open('rb') as src, staged.open('xb') as dest:
                if not stat.S_ISREG(os.fstat(src.fileno()).st_mode): raise InstallError('Нужен обычный файл пакета.')
                copied = 0
                while chunk := src.read(1024 * 1024):
                    copied += len(chunk)
                    if copied > LIMIT: raise InstallError('Пакет превышает допустимый размер.')
                    dest.write(chunk)
            verify(staged, data)
            files = package_files(staged, data)
            unowned = []
            for name in files:
                target = Path('/')/name
                if not target.exists() and not target.is_symlink(): continue
                owner = run(['/usr/bin/pacman', '-Qoq', '--', str(target)])
                if owner.returncode == 0:
                    if owner.stdout.strip() != PACKAGE:
                        raise InstallError('Файлы принадлежат другому пакету: ' + owner.stdout.strip() + '. Удали конфликтующий пакет через пакетный менеджер.')
                else:
                    unowned.append(name)
            # Back up before moving unowned legacy files. State is copied, never replaced.
            backup = Path('/var/backups/cachyvpn')/(time.strftime('%Y%m%dT%H%M%SZ', time.gmtime()) + '-' + str(os.getpid()))
            backup.mkdir(parents=True, mode=0o700, exist_ok=False)
            backup.chmod(0o700)
            active = run(['/usr/bin/systemctl', 'is-active', '--quiet', 'cachyvpn.service']).returncode == 0
            if active and run(['/usr/bin/systemctl', 'stop', 'cachyvpn.service']).returncode:
                raise InstallError('Не удалось остановить старую службу VPN.')
            moved = []
            installed = False
            try:
                existing = [name for name in files if (Path('/')/name).exists() or (Path('/')/name).is_symlink()]
                if Path('/var/lib/cachyvpn').exists(): existing.append('var/lib/cachyvpn')
                if existing:
                    result = run(['/usr/bin/bsdtar', '-cpf', str(backup/'before-install.tar'), '-C', '/', '--', *existing])
                    if result.returncode: raise InstallError('Не удалось создать резервную копию. Установка отменена.')
                    (backup/'before-install.tar').chmod(0o600)
                for name in unowned:
                    saved = backup/'unowned'/name; saved.parent.mkdir(parents=True, exist_ok=True)
                    shutil.move(str(Path('/')/name), str(saved)); moved.append(name)
                result = run(['/usr/bin/pacman', '-U', '--needed', '--noconfirm', '--', str(staged)], timeout=900)
                query = run(['/usr/bin/pacman', '-Q', PACKAGE])
                installed = query.returncode == 0 and query.stdout.strip() == PACKAGE + ' ' + data['packageVersion']
                if result.returncode or not installed:
                    raise InstallError('Пакетный менеджер не завершил установку. Резервная копия: ' + str(backup) + '.\n' + result.stderr[-2500:])
                if run(['/usr/bin/systemctl', 'daemon-reload']).returncode:
                    raise InstallError('Пакет установлен, но systemd не перечитал службы.')
                if run(['/usr/bin/systemctl', 'enable', 'cachyvpn.service']).returncode or run(['/usr/bin/systemctl', 'restart', 'cachyvpn.service']).returncode:
                    raise InstallError('Пакет установлен, но службу не удалось запустить.')
                if run(['/usr/bin/systemctl', 'is-active', '--quiet', 'cachyvpn.service']).returncode:
                    raise InstallError('Пакет установлен, но служба не отвечает. Проверь журнал cachyvpn.service.')
            except BaseException:
                if not installed:
                    for name in reversed(moved):
                        target = Path('/')/name
                        if not target.exists() and not target.is_symlink(): shutil.move(str(backup/'unowned'/name), str(target))
                if active: run(['/usr/bin/systemctl', 'start', 'cachyvpn.service'])
                raise


def gui(choose_file=False):
    if os.geteuid() == 0: raise InstallError('Запускай установщик от обычного пользователя.')
    check_platform()
    data = manifest()
    for tool in ('/usr/bin/kdialog', '/usr/bin/pkexec'):
        if not Path(tool).is_file(): raise InstallError('Для установки нужны kdialog и polkit. Используй инструкцию установки.')
    question = (f'Установить системную часть Grimhook VPN {data["version"]}?\n\n'
        'Пакет будет проверен по SHA-256 и установлен через pacman. Потребуется пароль администратора.\n'
        'Старая установка и профили будут скопированы в резервную копию.\n\n'
        'Служба Grimhook VPN перезапустится: её текущее VPN-соединение прервётся. NekoBox не изменяется.')
    if run(['/usr/bin/kdialog', '--title', 'Grimhook VPN', '--yesno', question], timeout=300).returncode:
        raise Cancelled()
    with tempfile.TemporaryDirectory(prefix='grimhook-download-') as name:
        package = Path(name)/data['filename']
        if choose_file:
            selected = run(['/usr/bin/kdialog', '--title', 'Выбери пакет Grimhook VPN ' + data['version'],
                '--getopenfilename', str(Path.home()), '*.pkg.tar.zst'], timeout=300)
            if selected.returncode or not selected.stdout.strip(): raise Cancelled()
            package = Path(selected.stdout.strip()).resolve()
            verify(package, data)
        else:
            download(data, package)
        result = run(['/usr/bin/pkexec', '/usr/bin/python3', '-I', str(Path(__file__).resolve()), '--apply', str(package)], timeout=1200)
        if result.returncode in (126, 127): raise Cancelled()
        if result.returncode:
            try: message = json.loads(result.stdout)['message']
            except (ValueError, KeyError, TypeError): message = 'Установка не завершена. Проверь пакет и разрешение администратора.'
            raise InstallError(message)
    # Only the same user's verified companion process is stopped; D-Bus activates
    # the new binary on the next widget refresh. The independent VPN stays running.
    reply = run(['/usr/bin/busctl', '--user', 'call', 'org.freedesktop.DBus',
        '/org/freedesktop/DBus', 'org.freedesktop.DBus', 'GetConnectionUnixProcessID',
        's', 'org.grimhook.VpnClient1'], timeout=5)
    if reply.returncode == 0 and re.fullmatch(r'u [0-9]+\n?', reply.stdout):
        pid = int(reply.stdout.split()[1])
        try:
            proc = Path('/proc')/str(pid)
            if proc.stat().st_uid == os.getuid() and os.readlink(proc/'exe') in ('/usr/bin/grimhook-vpn-client', '/usr/bin/grimhook-vpn-client (deleted)'):
                os.kill(pid, signal.SIGTERM)
        except (OSError, ValueError):
            pass
    return 'Системная часть установлена. Проверяем подключение к службе.'


def state_directory():
    directory = Path(os.environ.get('XDG_STATE_HOME') or Path.home()/'.local/state')/'grimhook-vpn'
    directory.mkdir(parents=True, mode=0o700, exist_ok=True)
    return directory


def write_state(answer):
    directory = state_directory()
    with tempfile.NamedTemporaryFile(mode='w', dir=directory, delete=False) as stream:
        json.dump(answer, stream, ensure_ascii=False)
        temporary = stream.name
    os.replace(temporary, directory/'installer.json')


def status():
    try:
        value = json.loads((state_directory()/'installer.json').read_text())
        if value.get('running'):
            age = time.time() - value.get('started', 0)
            pid = value.get('pid', 0)
            if age > 1800 or (pid and not (Path('/proc')/str(pid)).exists()):
                return {'running': False, 'success': False, 'message': 'Установщик завершился без ответа. Проверь состояние службы перед повторной установкой.'}
        return value
    except (OSError, ValueError, TypeError):
        return {'running': False, 'message': ''}


def launch(choose_file):
    directory = state_directory()
    lockfd = os.open(directory/'installer.lock', os.O_CREAT | os.O_RDWR | os.O_NOFOLLOW, 0o600)
    try:
        try: fcntl.flock(lockfd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError: return {'running': True, 'message': 'Установка уже выполняется.'}
        write_state({'running': True, 'started': time.time(), 'pid': 0, 'message': 'Запускаем установку…'})
        args = ['/usr/bin/python3', '-I', str(Path(__file__).resolve()), '--worker', str(lockfd)]
        if choose_file: args.append('--choose-file')
        subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL, start_new_session=True, pass_fds=(lockfd,))
        return {'running': True, 'message': 'Загрузка и установка системной части…'}
    finally:
        os.close(lockfd)


def notify_result(answer):
    # The confirmation dialog hides the panel popup. Always show the final result
    # outside Plasma as well, so a failed download cannot look like no action.
    if answer.get('cancelled'):
        return
    message = answer.get('message') or 'Установка не завершена.'
    options = ['--passivepopup', message, '8'] if answer.get('success') else ['--error', message]
    try:
        run(['/usr/bin/kdialog', '--title', 'Grimhook VPN', *options], timeout=300)
    except (OSError, subprocess.SubprocessError):
        pass  # The persistent result remains available in the widget.


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--choose-file', action='store_true')
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--apply', type=Path)
    group.add_argument('--status', action='store_true')
    group.add_argument('--worker', type=int, help=argparse.SUPPRESS)
    args = parser.parse_args()
    worker = args.worker is not None
    try:
        if args.apply:
            if os.geteuid() != 0: raise InstallError('Установка требует подтверждения администратора.')
            os.umask(0o077)
            install_package(args.apply, manifest())
            answer = {'success': True, 'message': 'Системная часть установлена.'}
        else:
            if os.geteuid() == 0: raise InstallError('Запускай установщик от обычного пользователя.')
            if args.status:
                answer = status()
            elif worker:
                os.fstat(args.worker)  # inherited flock keeps one worker alive per user
                write_state({'running': True, 'pid': os.getpid(), 'started': time.time(),
                    'message': 'Подтверди установку в окне KDE. Загрузка может занять несколько минут.'})
                answer = {'running': False, 'success': True, 'message': gui(args.choose_file)}
            else:
                answer = launch(args.choose_file)
        code = 0
    except Cancelled:
        answer = {'running': False, 'success': False, 'cancelled': True, 'message': 'Установка отменена.'}; code = 0
    except (InstallError, OSError, subprocess.SubprocessError) as error:
        answer = {'running': False, 'success': False, 'message': str(error)}; code = 1
    if worker:
        write_state(answer)
        os.close(args.worker)  # Do not keep the installer lock while showing the result.
        notify_result(answer)
    print(json.dumps(answer, ensure_ascii=False))
    return code

if __name__ == '__main__':
    sys.exit(main())
