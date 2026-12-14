import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.plasma.plasmoid

// Plasma 6 widget. All surface/text/state colours come from the user's KDE
// colour scheme; no custom dark/light mode toggle or hard-coded palette.
PlasmoidItem {
    id: root
    readonly property color foregroundColor: Kirigami.Theme.textColor

    VpnController { id: vpn }

    Plasmoid.icon: "network-vpn"
    Plasmoid.hasConfigurationInterface: true
    toolTipMainText: "Grimhook VPN"
    toolTipSubText: !vpn.initialized ? "Проверяем состояние" : !vpn.available ? "Системная часть недоступна" : vpn.verified ? "Сервер отвечает · " + vpn.latencyMs + " мс"
                    : vpn.running ? "Соединение не подтверждено"
                                  : "VPN отключён"
    switchWidth: Kirigami.Units.gridUnit * 19
    switchHeight: Kirigami.Units.gridUnit * 16

    compactRepresentation: MouseArea {
        id: compact
        implicitWidth: 24
        implicitHeight: 24
        Layout.minimumWidth: 22
        Layout.minimumHeight: 22
        hoverEnabled: true
        onClicked: root.expanded = !root.expanded

        Kirigami.Icon {
            anchors.centerIn: parent
            width: Math.min(18, Math.max(12, compact.width - 6))
            height: width
            source: "network-vpn"
            opacity: vpn.available ? 1.0 : 0.46
        }
        Rectangle {
            visible: vpn.running || vpn.transitioning || vpn.canCancel
            anchors.right: parent.right
            anchors.rightMargin: 1
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 1
            width: 7
            height: 7
            radius: 3.5
            color: vpn.verified ? Kirigami.Theme.positiveTextColor : Kirigami.Theme.neutralTextColor
            border.color: Kirigami.Theme.backgroundColor
            border.width: 1
        }
    }

    function openSettings() {
        // Plasma 6 exposes the widget's real Configure action through its
        // Applet object. Plasmoid.action() is not part of that API.
        const action = Plasmoid.internalAction("configure")
        if (action && action.enabled) {
            action.trigger()
            return
        }
        // Containments may handle the Configure signal themselves.
        if (Plasmoid.containment) {
            Plasmoid.containment.configureRequested(Plasmoid)
        }
    }

    fullRepresentation: Item {
        id: popup
        implicitWidth: Kirigami.Units.gridUnit * 22
        implicitHeight: Math.min(Kirigami.Units.gridUnit * 38, content.implicitHeight + 34 + footer.implicitHeight)
        Layout.minimumWidth: Kirigami.Units.gridUnit * 19
        Layout.preferredWidth: implicitWidth
        Layout.preferredHeight: implicitHeight

        readonly property var protocolOrder: ["VLESS", "TROJAN", "TUIC", "HYSTERIA2"]

        function protocolTitle(type) {
            if (type === "TROJAN") return "Trojan"
            if (type === "HYSTERIA2") return "Hysteria2"
            return type
        }
        function protocolLetter(type) {
            if (type === "VLESS") return "V"
            if (type === "TROJAN") return "T"
            if (type === "TUIC") return "U"
            return "H"
        }
        function protocolGroup(type) {
            for (let i = 0; i < vpn.protocols.length; i++) {
                if (vpn.protocols[i].type === type) return vpn.protocols[i]
            }
            return { "type": type, "count": 0, "firstId": "" }
        }
        function activeProfile() {
            for (let i = 0; i < vpn.profiles.length; i++) {
                if (vpn.profiles[i].id === vpn.activeId) return vpn.profiles[i]
            }
            return { "name": "Текущий сервер", "type": "", "engine": "singbox", "transport": "" }
        }
        function activeProtocol() { return activeProfile().type }

        Flickable {
            id: scroller
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: footer.top
            clip: true
            contentHeight: content.implicitHeight + 28
            boundsBehavior: Flickable.StopAtBounds
            flickableDirection: Flickable.VerticalFlick
            QQC2.ScrollBar.vertical: QQC2.ScrollBar {
                id: scrollBar
                policy: QQC2.ScrollBar.AsNeeded
                width: 6
                padding: 1
                minimumSize: 0.12
                hoverEnabled: true
                background: Item {}
                contentItem: Rectangle {
                    implicitWidth: 4
                    radius: width / 2
                    color: Kirigami.Theme.textColor
                    opacity: scrollBar.active || scrollBar.hovered ? 0.4 : 0.14
                    Behavior on opacity { NumberAnimation { duration: 120 } }
                }
            }

            ColumnLayout {
                id: content
                x: 14
                y: 14
                width: scroller.width - 28
                spacing: 10

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Kirigami.Icon {
                        source: "network-vpn"
                        Layout.preferredWidth: 20
                        Layout.preferredHeight: 20
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 1
                        QQC2.Label {
                            text: "Grimhook VPN"
                            font.bold: true
                            font.pointSize: Kirigami.Theme.defaultFont.pointSize
                        }
                        QQC2.Label {
                            Layout.fillWidth: true
                            text: !vpn.initialized ? "Проверяем системную часть" : vpn.canCancel ? "Ожидаем разрешение" : vpn.verified ? "Сервер отвечает · " + vpn.latencyMs + " мс" :
                                  vpn.state === "checking" || vpn.transitioning ? "Проверяем сервер" :
                                  vpn.running ? "Сервер не отвечает на проверку" :
                                  vpn.available ? "Готов к подключению" : "Системная часть недоступна"
                            font.pointSize: Kirigami.Theme.smallFont.pointSize
                            opacity: 0.7
                            elide: Text.ElideRight
                        }
                    }
                    QQC2.BusyIndicator {
                        running: vpn.busy || vpn.transitioning || vpn.state === "checking"
                        visible: running
                        Layout.preferredWidth: 21
                        Layout.preferredHeight: 21
                    }
                    QQC2.ToolButton {
                        icon.name: "view-refresh"
                        icon.width: 16
                        icon.height: 16
                        Layout.preferredWidth: 30
                        Layout.preferredHeight: 30
                        enabled: vpn.available && !vpn.busy
                        onClicked: vpn.refresh()
                        QQC2.ToolTip.visible: hovered
                        QQC2.ToolTip.text: "Обновить состояние"
                    }
                    QQC2.ToolButton {
                        id: settingsButton
                        objectName: "cachyvpnSettingsButton"
                        icon.name: "configure"
                        icon.width: 17
                        icon.height: 17
                        Layout.preferredWidth: 30
                        Layout.preferredHeight: 30
                        onClicked: root.openSettings()
                        QQC2.ToolTip.visible: hovered
                        QQC2.ToolTip.text: "Настройки · подписки и серверы"
                        Accessible.name: "Настройки Grimhook VPN"
                    }
                }

                SetupNotice {
                    Layout.fillWidth: true
                    Layout.topMargin: Kirigami.Units.largeSpacing
                    visible: vpn.initialized && !vpn.available
                    controller: vpn
                }
                QQC2.BusyIndicator {
                    Layout.alignment: Qt.AlignHCenter
                    running: !vpn.initialized
                    visible: running
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: vpn.available
                    spacing: 10
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 59
                        radius: 9
                        color: Kirigami.Theme.alternateBackgroundColor
                        border.width: 1
                        border.color: Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.2)

                        RowLayout {
                            anchors.fill: parent
                            anchors.margins: 11
                            spacing: 10
                            Rectangle {
                                Layout.preferredWidth: 8
                                Layout.preferredHeight: 8
                                radius: 4
                                color: vpn.verified ? Kirigami.Theme.positiveTextColor :
                                       vpn.running ? Kirigami.Theme.neutralTextColor :
                                                     Kirigami.Theme.disabledTextColor
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                QQC2.Label {
                                    Layout.fillWidth: true
                                    font.bold: true
                                    text: vpn.verified ? "Сервер доступен" :
                                          (vpn.state === "checking" || vpn.transitioning) ? "Проверка подключения" :
                                          vpn.running ? "Подключение не подтверждено" : "VPN отключён"
                                    elide: Text.ElideRight
                                }
                                QQC2.Label {
                                    Layout.fillWidth: true
                                    font.pointSize: Kirigami.Theme.smallFont.pointSize
                                    opacity: 0.75
                                    text: vpn.running ? popup.activeProfile().name +
                                          (vpn.verified && Plasmoid.configuration.showLatency ?
                                           " · " + vpn.latencyMs + " мс" : "") : "Выбери сервер ниже"
                                    textFormat: Text.PlainText
                                    elide: Text.ElideRight
                                }
                            }
                            QQC2.ToolButton {
                                visible: vpn.running || vpn.transitioning || vpn.canCancel
                                enabled: vpn.available && !vpn.busy
                                icon.name: "network-connect"
                                icon.width: 16
                                icon.height: 16
                                onClicked: vpn.probeNow()
                                QQC2.ToolTip.visible: hovered
                                QQC2.ToolTip.text: "Проверить сервер"
                            }
                        }
                    }

                    QQC2.Label {
                        Layout.fillWidth: true
                        visible: vpn.running && vpn.useTun && !vpn.tunPresent
                        text: "Системное подключение не готово. Открой настройки сети."
                        color: Kirigami.Theme.negativeTextColor
                        wrapMode: Text.Wrap
                        font.pointSize: Kirigami.Theme.smallFont.pointSize
                    }

                    RowLayout {
                        visible: vpn.running || vpn.transitioning || vpn.canCancel
                        Layout.fillWidth: true
                        spacing: Kirigami.Units.smallSpacing
                        QQC2.Button {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 36
                            enabled: vpn.available && !vpn.busy && vpn.running && !vpn.transitioning
                            text: "Повторить"
                            icon.name: "view-refresh"
                            onClicked: vpn.reconnect()
                            QQC2.ToolTip.text: "Переподключиться к выбранному серверу"
                            QQC2.ToolTip.visible: hovered
                        }
                        QQC2.Button {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 36
                            enabled: vpn.available && (!vpn.busy || vpn.canCancel)
                            text: (vpn.transitioning || vpn.canCancel) ? "Отменить / отключить" : "Отключить VPN"
                            icon.name: "media-playback-stop"
                            icon.width: 16
                            icon.height: 16
                            onClicked: vpn.deactivate()
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        QQC2.Label {
                            Layout.fillWidth: true
                            text: !vpn.useTun ? "Локальный прокси" : vpn.routingMode === "selected" ?
                                  "VPN только для выбранных ресурсов" : "Весь трафик через VPN"
                            font.pointSize: Kirigami.Theme.smallFont.pointSize
                            wrapMode: Text.Wrap
                            opacity: 0.75
                        }
                        QQC2.ToolButton {
                            text: "Изменить"
                            onClicked: root.openSettings()
                            QQC2.ToolTip.visible: hovered
                            QQC2.ToolTip.text: "Выбери раздел «Сеть» в настройках"
                        }
                    }

                    QQC2.Label {
                        visible: !vpn.useTun
                        Layout.fillWidth: true
                        text: "Выбери прокси в настройках приложений, которые должны использовать VPN."
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        font.pointSize: Kirigami.Theme.smallFont.pointSize
                        opacity: 0.75
                    }
                    QQC2.Button {
                        visible: !vpn.useTun
                        Layout.fillWidth: true
                        text: "Настройки прокси KDE"
                        icon.name: "configure"
                        onClicked: vpn.openProxySettings()
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        QQC2.Label {
                            text: "Протоколы"
                            font.bold: true
                        }
                        Item { Layout.fillWidth: true }
                        QQC2.Label {
                            text: vpn.profiles.length + " узл."
                            opacity: 0.66
                            font.pointSize: Kirigami.Theme.smallFont.pointSize
                        }
                    }

                    GridLayout {
                        id: protocolGrid
                        Layout.fillWidth: true
                        columns: width < Kirigami.Units.gridUnit * 18 ? 1 : 2
                        columnSpacing: Kirigami.Units.smallSpacing * 2
                        rowSpacing: Kirigami.Units.smallSpacing * 2

                        Repeater {
                            model: popup.protocolOrder
                            delegate: QQC2.Button {
                                id: protocolButton
                                required property string modelData
                                readonly property var groupData: popup.protocolGroup(modelData)
                                readonly property bool selected: vpn.running && popup.activeProtocol() === modelData
                                readonly property bool availableProtocol: groupData.count > 0
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                Layout.preferredWidth: 150
                                Layout.preferredHeight: Math.max(66, implicitContentHeight + topPadding + bottomPadding)
                                leftPadding: Kirigami.Units.largeSpacing
                                rightPadding: Kirigami.Units.largeSpacing
                                topPadding: Kirigami.Units.smallSpacing
                                bottomPadding: Kirigami.Units.smallSpacing
                                enabled: vpn.available && !vpn.busy && !vpn.running && !vpn.transitioning && availableProtocol
                                onClicked: vpn.activate(groupData.firstId)
                                QQC2.ToolTip.visible: hovered
                                QQC2.ToolTip.text: selected ? "Подключённый протокол" :
                                                      !availableProtocol ? "Нет серверов" :
                                                      vpn.running ? "Сначала отключи VPN" :
                                                      "Подключить " + popup.protocolTitle(modelData)

                                background: Rectangle {
                                    radius: 10
                                    color: protocolButton.selected ?
                                           Qt.rgba(Kirigami.Theme.highlightColor.r,
                                                   Kirigami.Theme.highlightColor.g,
                                                   Kirigami.Theme.highlightColor.b, 0.16) :
                                           Kirigami.Theme.alternateBackgroundColor
                                    border.width: protocolButton.selected ? 2 : 1
                                    border.color: protocolButton.selected ? Kirigami.Theme.highlightColor :
                                                  Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.2)
                                }
                                contentItem: RowLayout {
                                    spacing: Kirigami.Units.smallSpacing * 2
                                    Rectangle {
                                        Layout.preferredWidth: 30
                                        Layout.preferredHeight: 30
                                        Layout.alignment: Qt.AlignVCenter
                                        radius: 8
                                        color: Kirigami.Theme.backgroundColor
                                        border.width: 1
                                        border.color: Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.2)
                                        QQC2.Label {
                                            anchors.centerIn: parent
                                            text: popup.protocolLetter(protocolButton.modelData)
                                            font.bold: true
                                            font.pointSize: Kirigami.Theme.defaultFont.pointSize
                                            color: protocolButton.selected ? Kirigami.Theme.highlightColor :
                                                   Kirigami.Theme.textColor
                                        }
                                    }
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        spacing: 2
                                        QQC2.Label {
                                            Layout.fillWidth: true
                                            font.bold: true
                                            font.pointSize: Kirigami.Theme.defaultFont.pointSize
                                            color: Kirigami.Theme.textColor
                                            text: popup.protocolTitle(protocolButton.modelData)
                                            elide: Text.ElideRight
                                        }
                                        QQC2.Label {
                                            Layout.fillWidth: true
                                            font.pointSize: Kirigami.Theme.smallFont.pointSize
                                            text: protocolButton.availableProtocol ?
                                                  "Серверов: " + protocolButton.groupData.count : "Нет серверов"
                                            elide: Text.ElideRight
                                            color: Kirigami.Theme.disabledTextColor
                                        }
                                    }
                                    QQC2.Label {
                                        Layout.preferredWidth: 15
                                        horizontalAlignment: Text.AlignHCenter
                                        font.bold: protocolButton.selected
                                        font.pointSize: Kirigami.Theme.smallFont.pointSize
                                        text: protocolButton.selected ? "●" : ""
                                        color: protocolButton.selected ? Kirigami.Theme.highlightColor :
                                               Kirigami.Theme.textColor
                                    }
                                }
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        visible: Plasmoid.configuration.showServerList && vpn.profiles.length > 0
                        QQC2.Label { text: "Серверы"; font.bold: true }
                        Item { Layout.fillWidth: true }
                        QQC2.ToolButton {
                            text: "Настройки"
                            icon.name: "configure"
                            enabled: true
                            onClicked: root.openSettings()
                            QQC2.ToolTip.visible: hovered
                            QQC2.ToolTip.text: "Открыть настройки подписок и серверов"
                        }
                    }
                    ListView {
                        id: profileList
                        visible: Plasmoid.configuration.showServerList && vpn.profiles.length > 0
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.min(4, vpn.profiles.length) * 47
                        model: vpn.profiles
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds
                        delegate: QQC2.ItemDelegate {
                            id: entry
                            required property var modelData
                            width: profileList.width
                            height: Math.max(47, implicitContentHeight + topPadding + bottomPadding)
                            enabled: vpn.available && !vpn.busy && !vpn.running && !vpn.transitioning
                            leftPadding: Kirigami.Units.largeSpacing
                            rightPadding: Kirigami.Units.largeSpacing
                            highlighted: vpn.running && vpn.activeId === modelData.id
                            Kirigami.Theme.inherit: false
                            Kirigami.Theme.colorSet: Kirigami.Theme.View
                            Kirigami.Theme.colorGroup: Kirigami.Theme.Active
                            background: Rectangle {
                                radius: 7
                                color: entry.highlighted ?
                                       Qt.rgba(Kirigami.Theme.highlightColor.r,
                                               Kirigami.Theme.highlightColor.g,
                                               Kirigami.Theme.highlightColor.b, 0.12) :
                                       entry.hovered && entry.enabled ? Kirigami.Theme.alternateBackgroundColor : "transparent"
                            }
                            onClicked: vpn.activate(modelData.id)
                            QQC2.ToolTip.visible: hovered && modelData.warnings && modelData.warnings.length > 0
                            QQC2.ToolTip.text: modelData.warnings ? modelData.warnings.join("\n") : ""
                            contentItem: RowLayout {
                                opacity: entry.enabled || entry.highlighted ? 1.0 : 0.6
                                spacing: Kirigami.Units.largeSpacing
                                Kirigami.Icon {
                                    source: "network-vpn"
                                    color: entry.highlighted ? root.foregroundColor : Kirigami.Theme.textColor
                                    Layout.preferredWidth: 18
                                    Layout.preferredHeight: 18
                                    opacity: 0.75
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 1
                                    QQC2.Label {
                                        Layout.fillWidth: true
                                        color: entry.highlighted ? root.foregroundColor : Kirigami.Theme.textColor
                                        text: entry.modelData.name + (entry.modelData.warnings && entry.modelData.warnings.length ? " · есть ограничения" : "")
                                        font.pointSize: Kirigami.Theme.smallFont.pointSize
                                        elide: Text.ElideRight
                                        textFormat: Text.PlainText
                                    }
                                    QQC2.Label {
                                        Layout.fillWidth: true
                                        color: entry.highlighted ? root.foregroundColor : Kirigami.Theme.textColor
                                        text: popup.protocolTitle(entry.modelData.type)
                                        font.pointSize: Kirigami.Theme.smallFont.pointSize
                                        opacity: 0.7
                                        elide: Text.ElideRight
                                        textFormat: Text.PlainText
                                    }
                                }
                                Kirigami.Icon {
                                    color: entry.highlighted ? root.foregroundColor : Kirigami.Theme.textColor
                                    source: entry.highlighted ? "emblem-default" : "media-playback-start"
                                    Layout.preferredWidth: 16
                                    Layout.preferredHeight: 16
                                }
                            }
                        }
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        visible: vpn.profiles.length === 0
                        text: "Нет серверов. Добавь подписку или ссылку через настройки виджета."
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignHCenter
                        opacity: 0.72
                    }

                    QQC2.Label {
                        Layout.fillWidth: true
                        visible: vpn.error.length > 0
                        text: "Не удалось выполнить действие. Проверь настройки подключения."
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        maximumLineCount: 3
                        elide: Text.ElideRight
                        font.pointSize: Kirigami.Theme.smallFont.pointSize
                        color: Kirigami.Theme.negativeTextColor
                    }
                }

            }
        }
        ColumnLayout {
            id: footer
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.leftMargin: 14
            anchors.rightMargin: 14
            anchors.bottomMargin: 6
            spacing: 4
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g,
                               Kirigami.Theme.textColor.b, 0.12)
            }
            RowLayout {
                Layout.fillWidth: true
                QQC2.Label {
                    text: "Made in Belarus"
                    font.pointSize: Kirigami.Theme.smallFont.pointSize
                    font.letterSpacing: 0.35
                    opacity: 0.65
                }
                Item { Layout.fillWidth: true }
                QQC2.ToolButton {
                    text: "Banditzx"
                    font.pointSize: Kirigami.Theme.smallFont.pointSize
                    onClicked: Qt.openUrlExternally("https://github.com/Banditzx")
                    QQC2.ToolTip.visible: hovered
                    QQC2.ToolTip.text: "Разработчик · GitHub"
                    Accessible.name: "Banditzx на GitHub"
                }
            }
        }

    }
}
