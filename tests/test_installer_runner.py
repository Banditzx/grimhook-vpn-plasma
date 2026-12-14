#!/usr/bin/env python3
"""Exercise the actual Plasma executable engine using a harmless fixture script."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

p = argparse.ArgumentParser()
p.add_argument('--source', required=True, type=Path)
p.add_argument('--renderer', required=True)
args = p.parse_args()
with tempfile.TemporaryDirectory(prefix='grimhook-runner-') as name:
    base = Path(name)
    fixture = base/"installer ' $(touch INJECTED) `touch INJECTED2`.py"
    fixture.write_text('import json,sys\nprint(json.dumps(dict(success=True, message="fixture" if "--choose-file" in sys.argv else "wrong")))\n')
    widget = base/'plasmoid'
    shutil.copytree(args.source/'plasmoid', widget)
    (widget/'contents/ui/InstallerFixture.qml').write_text('''import QtQuick
Item {
    property bool installerDone: false
    InstallerRunner {
        id: runner
        scriptPath: SCRIPT
        onResult: function(data) { parent.installerDone = data.success === true && data.message === "fixture" }
    }
    Component.onCompleted: runner.execute(false, true)
}
'''.replace('SCRIPT', json.dumps(fixture.as_uri())))
    env = dict(os.environ, DBUS_SYSTEM_BUS_ADDRESS=os.environ['DBUS_SESSION_BUS_ADDRESS'],
        QT_QPA_PLATFORM='offscreen', QT_QUICK_BACKEND='software', CACHYVPN_UI_FIXTURE='1',
        CACHYVPN_UI_INSTALLER_CHECK='1', XDG_CONFIG_HOME=str(base/'config'), XDG_CACHE_HOME=str(base/'cache'))
    result = subprocess.run([args.renderer, str(widget), str(base/'runner.png'), 'InstallerFixture.qml'],
        env=env, cwd=base, capture_output=True, timeout=12)
    assert result.returncode == 0, (result.stdout+result.stderr).decode()[:2500]
    assert not (base/'INJECTED').exists() and not (base/'INJECTED2').exists()
    print('PASS: Plasma runner invokes only the fixture script; quotes, spaces and shell metacharacters are preserved safely')
