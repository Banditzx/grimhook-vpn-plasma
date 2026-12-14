import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.cachyvpn.controller 1.0

Item {
    id: page
    implicitWidth: 470
    implicitHeight: 420

    VpnController { id: vpn }
    Connections {
        target: vpn
        function onImportSucceeded() { linkInput.clear() }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Kirigami.Units.largeSpacing
        spacing: Kirigami.Units.smallSpacing * 2

        Kirigami.Heading {
            level: 2
            text: "Добавить отдельный сервер"
            Layout.fillWidth: true
        }
        QQC2.Label {
            text: "Поддерживаются ссылки vless://, trojan://, tuic://, hy2:// и hysteria2://"
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            opacity: 0.75
        }
        QQC2.TextField {
            id: linkInput
            Layout.fillWidth: true
            placeholderText: "vless://…"
            echoMode: TextInput.Password
            selectByMouse: true
            enabled: vpn.available && !vpn.busy
            onAccepted: {
                if (text.trim().length > 0) vpn.importLink(text)
            }
        }
        QQC2.Button {
            text: "Добавить сервер"
            icon.name: "list-add"
            Layout.alignment: Qt.AlignRight
            enabled: vpn.available && !vpn.busy && linkInput.text.trim().length > 0
            onClicked: vpn.importLink(linkInput.text)
        }
        QQC2.Label {
            text: vpn.importSummary
            visible: vpn.importSummary.length > 0
            color: Kirigami.Theme.positiveTextColor
            textFormat: Text.PlainText
            Layout.fillWidth: true
            wrapMode: Text.Wrap
        }
        QQC2.Label {
            text: vpn.error
            visible: vpn.error.length > 0
            color: Kirigami.Theme.negativeTextColor
            textFormat: Text.PlainText
            Layout.fillWidth: true
            wrapMode: Text.Wrap
        }
        QQC2.Label {
            text: "Серверы, добавленные вручную · " + vpn.manualProfiles.length
            font.bold: true
            Layout.topMargin: Kirigami.Units.largeSpacing
        }
        QQC2.Label {
            visible: vpn.manualProfiles.length === 0
            text: "Ручных серверов пока нет. Узлы из подписок находятся во вкладке «Подписки»."
            wrapMode: Text.Wrap
            Layout.fillWidth: true
            opacity: 0.65
        }
        QQC2.ScrollView {
            id: serverView
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: vpn.manualProfiles.length > 0
            clip: true
            contentWidth: availableWidth
            Column {
                width: serverView.availableWidth
                spacing: 4
                Repeater {
                    model: vpn.manualProfiles
                    delegate: RowLayout {
                        id: serverRow
                        required property var modelData
                        width: parent.width
                        height: Math.max(45, implicitHeight)
                        spacing: Kirigami.Units.smallSpacing
                        Kirigami.Icon {
                            source: "network-vpn"
                            Layout.preferredWidth: 20
                            Layout.preferredHeight: 20
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            QQC2.Label {
                                text: serverRow.modelData.name + (serverRow.modelData.warnings && serverRow.modelData.warnings.length ? " · есть ограничения" : "")
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                textFormat: Text.PlainText
                            }
                            QQC2.Label {
                                text: serverRow.modelData.type + (serverRow.modelData.warnings && serverRow.modelData.warnings.length ? "\n" + serverRow.modelData.warnings.join("\n") : "")
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                                opacity: 0.6
                                font.pixelSize: 11
                            }
                        }
                        QQC2.ToolButton {
                            icon.name: "edit-delete"
                            enabled: vpn.available && !vpn.busy && (!vpn.running || vpn.activeId !== serverRow.modelData.id)
                            onClicked: {
                                confirmDelete.profileId = serverRow.modelData.id
                                confirmDelete.profileName = serverRow.modelData.name
                                confirmDelete.open()
                            }
                            QQC2.ToolTip.visible: hovered
                            QQC2.ToolTip.text: "Удалить сервер"
                        }
                    }
                }
            }
        }
        QQC2.Label {
            text: "Изменения списка серверов сохраняются сразу. Для удаления подключённого сервера сначала отключи VPN."
            Layout.fillWidth: true
            opacity: 0.65
            font.pixelSize: 11
            wrapMode: Text.Wrap
        }
    }

    QQC2.Dialog {
        id: confirmDelete
        property string profileId: ""
        property string profileName: ""
        parent: page
        anchors.centerIn: parent
        modal: true
        title: "Удалить сервер?"
        standardButtons: QQC2.Dialog.Yes | QQC2.Dialog.No
        onAccepted: vpn.removeProfile(profileId)
        contentItem: QQC2.Label {
            text: "Профиль «" + confirmDelete.profileName + "» будет удалён с компьютера."
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            width: 300
        }
    }
}
