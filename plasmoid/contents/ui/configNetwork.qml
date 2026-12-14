import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.cachyvpn.controller 1.0

Item {
    implicitWidth: 470
    implicitHeight: 540
    VpnController { id: vpn }
    QQC2.ScrollView {
        id: scroll
        anchors.fill: parent
        anchors.margins: Kirigami.Units.largeSpacing
        contentWidth: availableWidth
        ColumnLayout {
            width: scroll.availableWidth
            spacing: Kirigami.Units.largeSpacing
            Kirigami.Heading { text: "Сеть"; level: 2 }
            RoutingEditor {
                objectName: "routingEditor"
                Layout.fillWidth: true
                controller: vpn
            }
            QQC2.CheckBox {
                objectName: "ipv4OnlyDnsSwitch"
                text: "Совместимость с сетями IPv4"
                checked: vpn.ipv4OnlyDns
                enabled: vpn.available && !vpn.busy && !vpn.running && !vpn.transitioning
                onToggled: vpn.setIpv4OnlyDns(checked)
            }
            QQC2.Label {
                Layout.fillWidth: true
                text: "Оставь включённым, если некоторые сайты не открываются. Для Trojan, TUIC и Hysteria2 будут выбираться IPv4-адреса сайтов."
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                opacity: 0.75
            }
            QQC2.Label {
                Layout.fillWidth: true
                text: "Правила ресурсов сохраняются отдельной кнопкой, остальные параметры — сразу. Для изменения сначала отключи VPN."
                wrapMode: Text.Wrap
                opacity: 0.65
            }
            QQC2.ToolButton {
                id: details
                text: checked ? "Скрыть подробности подключения" : "Подробности подключения"
                checkable: true
                icon.name: checked ? "arrow-up" : "arrow-down"
            }
            QQC2.GroupBox {
                Layout.fillWidth: true
                visible: details.checked
                title: "Проверка соединения"
                ColumnLayout {
                    width: parent.width
                    spacing: Kirigami.Units.smallSpacing * 2
                    QQC2.ComboBox {
                        Layout.fillWidth: true
                        model: ["Системное подключение (TUN)", "Только ручной HTTP-прокси"]
                        currentIndex: vpn.useTun ? 0 : 1
                        enabled: vpn.available && !vpn.busy && !vpn.running && !vpn.transitioning
                        onActivated: vpn.setTunMode(currentIndex === 0)
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        visible: !vpn.useTun
                        text: "HTTP-прокси: 127.0.0.1:2080. Работает только для настроенных на него приложений."
                        wrapMode: Text.Wrap
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        text: vpn.useTun ? (vpn.tunPresent ? "Сетевой интерфейс создан." : "Сетевой интерфейс не создан.") : "Выбран режим локального прокси."
                        wrapMode: Text.Wrap
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        text: vpn.systemReachability === "ok" ? "Доступ к Интернету проверен. Маршрут через VPN отдельно не подтверждён." :
                              vpn.systemReachability === "failed" ? "Проверка доступа к Интернету не прошла." :
                              vpn.systemReachability === "checking" ? "Проверяем доступ к Интернету…" :
                              "Доступ к Интернету для приложений ещё не проверен."
                        wrapMode: Text.Wrap
                    }
                    QQC2.Button {
                        text: "Проверить доступ к Интернету"
                        icon.name: "network-connect"
                        enabled: vpn.running && vpn.useTun && vpn.verified && vpn.systemReachability !== "checking"
                        onClicked: vpn.testSystemNetwork()
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        text: "При неисправном VPN проверочный запрос может пройти напрямую и раскрыть IP тестовому серверу."
                        wrapMode: Text.Wrap
                        font.pointSize: Kirigami.Theme.smallFont.pointSize
                        opacity: 0.7
                    }
                }
            }
            QQC2.Label {
                Layout.fillWidth: true
                text: "Автоматическая блокировка трафика при обрыве соединения не предусмотрена."
                wrapMode: Text.Wrap
                font.pointSize: Kirigami.Theme.smallFont.pointSize
                opacity: 0.65
            }
            QQC2.BusyIndicator {
                running: vpn.busy
                visible: running
                Layout.preferredWidth: 24
                Layout.preferredHeight: 24
            }
            QQC2.Label {
                Layout.fillWidth: true
                visible: vpn.error.length > 0
                text: vpn.error
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                color: Kirigami.Theme.negativeTextColor
            }
        }
    }
}
