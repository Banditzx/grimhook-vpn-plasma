#!/usr/bin/env python3
"""Static installation/QML/privacy checks; C++ compilation still needs Qt 6."""
from pathlib import Path
import json
import xml.etree.ElementTree as ET

root = Path(__file__).resolve().parents[1]
widget = json.loads((root / 'plasmoid/metadata.json').read_text())
assert widget['X-Plasma-API-Minimum-Version'] == '6.2'
assert widget['KPlugin']['Version'] == '0.5.0'
assert widget['KPlugin']['Id'] == 'org.cachyvpn.widget'
assert widget['KPackageStructure'] == 'Plasma/Applet'
policy = ET.parse(root / 'packaging/org.cachyvpn.policy').getroot()
actions = {a.attrib.get('id') for a in policy.findall('action')}
assert actions == {'org.cachyvpn.view', 'org.cachyvpn.manage'}
assert ET.parse(root / 'packaging/org.cachyvpn.Manager1.conf').getroot().tag == 'busconfig'
icon = root / 'plasmoid/contents/icons/cachyvpn.svg'
assert ET.parse(icon).getroot().tag.endswith('svg')
qml = (root / 'plasmoid/contents/ui/main.qml').read_text()
assert 'import org.cachyvpn.controller' not in qml
assert 'PlasmoidItem {' in qml, 'Plasma 6 root must be a PlasmoidItem'
assert 'Plasmoid.preferredRepresentation' not in qml.split('//', 1)[0], 'do not set Plasma 6 representation on Plasmoid attached object'
assert not any(line.lstrip().startswith('Plasmoid.preferredRepresentation:') for line in qml.splitlines()), 'Plasma 5 attached preferredRepresentation crashes Plasma 6'
assert 'compactRepresentation: MouseArea {' in qml
assert 'fullRepresentation: Item {' in qml
for method in ('activate', 'deactivate', 'refresh', 'probeNow'):
    assert f'vpn.{method}(' in qml, method
assert 'settingsMode' not in qml, 'the popup should not contain a second settings page'
assert 'importSubscription' not in qml, 'secret subscription URLs must be entered only in native settings'
assert 'Plasmoid.internalAction("configure")' in qml, 'gear should invoke the Plasma 6 configure action'
assert 'onClicked: root.openSettings()' in qml, 'gear must be clickable'
assert 'objectName: "cachyvpnSettingsButton"' in qml, 'gear should have a stable identity'
assert 'Добавить сервер"' not in qml, 'server import must not appear in the popup'
assert 'linkField' not in qml and 'importSection' not in qml, 'old import controls still in popup'
assert 'Layout.fillHeight: true' not in qml, 'avoid giant blank popup spacer'
assert 'Math.min(18, Math.max(12, compact.width - 6))' in qml, 'compact icon should be <=18px'
assert 'Kirigami.Theme.' in qml, 'popup must adapt to KDE colour scheme'
assert 'leftPadding: Kirigami.Units.largeSpacing' in qml, 'buttons need inner spacing'
assert 'Сервер доступен' in qml, 'do not mistake outbound probe for OS VPN'
assert 'vpn.tunPresent' in qml, 'show native TUN interface status'
assert 'vpn.testSystemNetwork()' in (root / 'plasmoid/contents/ui/configNetwork.qml').read_text(), 'network diagnostics belong in settings'
assert '#' not in qml, 'no hardcoded hex colours for primary Plasma UI'
assert 'vpn.setTunMode(' in (root / 'plasmoid/contents/ui/configNetwork.qml').read_text(), 'manual proxy mode stays in network settings'
assert 'enabled: vpn.available && !vpn.busy && !vpn.running' in qml
assert 'Plasmoid.configuration.showServerList' in qml
assert 'Plasmoid.configuration.showLatency' in qml
config = (root / 'plasmoid/contents/config/config.qml').read_text()
for page in ('configSubscriptions.qml', 'configServers.qml', 'configAppearance.qml', 'configNetwork.qml'):
    assert page in config
    assert (root / 'plasmoid/contents/ui' / page).exists()
assert 'ConfigModel' in config and 'ConfigCategory' in config
config_xml = ET.parse(root / 'plasmoid/contents/config/main.xml').getroot()
assert 'kcfg' in config_xml.tag
sub_ui = (root / 'plasmoid/contents/ui/configSubscriptions.qml').read_text()
assert 'vpn.importSubscription(' in sub_ui and 'vpn.removeSubscription(' in sub_ui
assert 'TextInput.Password' in sub_ui, 'sensitive URLs masked by default'
assert 'vpn.subscriptions' in sub_ui
servers_ui = (root / 'plasmoid/contents/ui/configServers.qml').read_text()
assert 'vpn.importLink(' in servers_ui and 'vpn.removeProfile(' in servers_ui
assert 'vpn.manualProfiles' in servers_ui
appearance = (root / 'plasmoid/contents/ui/configAppearance.qml').read_text()
assert 'cfg_showServerList' in appearance and 'cfg_showLatency' in appearance
backend = (root / 'client/vpnclient.cpp').read_text()
assert 'testSystemNetwork' in backend and 'm_systemNetwork.setProxy' in backend
assert 'Never send this request automatically' in backend
assert 'systemReachability' in (root / 'client/vpnclient.h').read_text()
for expected in ('ManualRedirectPolicy', 'setTransferTimeout', 'QCryptographicHash::Sha256',
                 'ImportSubscription', 'SourcesJson', 'RemoveSubscription', 'reply->abort()', 'transitioning()) return'):
    assert expected in backend, expected
manager = (root / 'src/manager.cpp').read_text()
assert '#include <QDBusMessage>' in manager
for expected in ('ImportSubscription', 'RemoveSubscription', 'SourcesJson', 'm_profiles = oldList', 'sourceId', 'sourceName', 'm_options.xray', 'm_xrayProbeNetwork',
                 'QNetworkProxy::HttpProxy', 'm_xrayProbeNetwork.get(request)', 'QRandomGenerator::system()'):
    assert expected in manager, expected
parser = (root / 'src/subscription.cpp').read_text()
for expected in ('fromBase64Encoding', 'kMaxSubscriptionBytes', 'duplicates',
                 'parseShareLink', 'skipped'):
    assert expected in parser, expected
profile = (root / 'src/profile.cpp').read_text()
for expected in ('vless', 'trojan', 'tuic', 'hysteria2', 'auto_redirect', 'dns_mode', 'fd7a:115c:a1e0', 'makeXrayOutbound', 'buildXrayConfig', 'autoSystemRoutingTable'):
    assert expected in profile, expected
cmake = (root / 'CMakeLists.txt').read_text()
assert 'Qt6::Network' in cmake and 'src/subscription.cpp' in cmake
assert 'icons/hicolor/scalable/apps' in cmake
assert 'plasma-plasmashell.service' in (root / 'scripts/install-cachyos.sh').read_text(), 'installer should offer Plasma reload'
assert (root / 'scripts/diagnose-network.sh').exists()
assert 'startProbeWithIndex' in manager, 'outbound probe should retry alternative endpoint'
print('PASS: Plasma 6 ConfigModel, settings gear, no popup import controls, adaptive popup, small icon, exclusive protocol buttons, '
      'subscription parser plumbing, HTTPS constraints, DBus/Polkit and persistence')

# Catch lost non-default XHTTP/REALITY params before packaging another release.
assert 'mldsa65Verify' in profile and '"pqv"' in profile
assert '"extra"' in profile and 'QJsonDocument::fromJson(extraString.toUtf8()' in profile
assert 'xPaddingObfsMode' in (root / 'tests/test_profiles.cpp').read_text()
print('PASS: large PQV and percent-encoded XHTTP extra have parser regression coverage')

# 0.3.7: probe tests real HTTPS through an HTTP proxy, not a Clash API delay metric.
assert 'ProxyConnectionRefusedError' in manager
assert 'm_xrayProbeNetwork.get(request)' in manager
assert '/proxies/proxy/delay' not in manager
assert 'void VpnClient::reconnect()' in backend
assert 'vpn.reconnect()' in qml
assert '19083' in profile
print('PASS: end-to-end loopback proxy HTTPS health check, reconnect control')

controller = (root / 'plasmoid/contents/ui/VpnController.qml').read_text()
assert 'org.kde.plasma.workspace.dbus' in controller
assert 'SetupNotice' in qml
for file in (root / 'plasmoid').rglob('*.qml'):
    assert 'import org.cachyvpn.controller' not in file.read_text()
assert 'add_library(cachyvpnqml' not in cmake
assert (root / 'packaging/org.grimhook.VpnClient1.service').exists()
print('PASS: standalone QML package and per-user D-Bus companion; no custom QML plugin')
