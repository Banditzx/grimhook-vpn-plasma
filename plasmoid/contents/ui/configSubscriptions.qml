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
        function onSubscriptionImported() { subscriptionField.clear() }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Kirigami.Units.largeSpacing
        spacing: Kirigami.Units.smallSpacing * 2

        Kirigami.Heading {
            text: "Подписки"
            level: 2
            Layout.fillWidth: true
        }
        QQC2.Label {
            Layout.fillWidth: true
            text: "Вставь HTTPS-ссылку SUB. Импортируются VLESS (включая XHTTP через Xray), Trojan, TUIC и Hysteria2."
            wrapMode: Text.Wrap
            opacity: 0.75
        }
        QQC2.TextField {
            id: subscriptionField
            Layout.fillWidth: true
            placeholderText: "https://example.org/sub/…"
            echoMode: showLink.checked ? TextInput.Normal : TextInput.Password
            selectByMouse: true
            enabled: vpn.available && !vpn.busy
            onAccepted: {
                if (text.trim().length > 0) vpn.importSubscription(text)
            }
        }
        RowLayout {
            Layout.fillWidth: true
            QQC2.CheckBox {
                id: showLink
                text: "Показать ссылку"
            }
            Item { Layout.fillWidth: true }
            QQC2.Button {
                text: "Импортировать / обновить"
                icon.name: "download"
                enabled: vpn.available && !vpn.busy && subscriptionField.text.trim().length > 0
                onClicked: vpn.importSubscription(subscriptionField.text)
            }
        }
        QQC2.BusyIndicator {
            running: vpn.busy
            visible: running
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredWidth: 24
            Layout.preferredHeight: 24
        }
        QQC2.Label {
            Layout.fillWidth: true
            visible: vpn.importSummary.length > 0
            text: vpn.importSummary
            color: Kirigami.Theme.positiveTextColor
            wrapMode: Text.Wrap
        }
        QQC2.Label {
            Layout.fillWidth: true
            visible: vpn.error.length > 0
            text: vpn.error
            color: Kirigami.Theme.negativeTextColor
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
        }
        QQC2.Label {
            text: "Установленные подписки · " + vpn.subscriptions.length
            font.bold: true
            Layout.topMargin: Kirigami.Units.largeSpacing
        }
        QQC2.Label {
            visible: vpn.subscriptions.length === 0
            text: "Подписок пока нет."
            opacity: 0.6
            Layout.fillWidth: true
        }
        QQC2.ScrollView {
            id: sourcesView
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: vpn.subscriptions.length > 0
            clip: true
            contentWidth: availableWidth
            Column {
                width: sourcesView.availableWidth
                spacing: 4
                Repeater {
                    model: vpn.subscriptions
                    delegate: RowLayout {
                        id: sourceRow
                        required property var modelData
                        width: parent.width
                        height: 45
                        spacing: Kirigami.Units.smallSpacing
                        Kirigami.Icon {
                            source: "network-server"
                            Layout.preferredWidth: 20
                            Layout.preferredHeight: 20
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            QQC2.Label {
                                text: sourceRow.modelData.name
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                textFormat: Text.PlainText
                            }
                            QQC2.Label {
                                text: sourceRow.modelData.count + " узлов"
                                opacity: 0.65
                                font.pixelSize: 11
                            }
                        }
                        QQC2.ToolButton {
                            icon.name: "edit-delete"
                            enabled: vpn.available && !vpn.busy
                            onClicked: {
                                confirmDelete.sourceId = sourceRow.modelData.id
                                confirmDelete.sourceName = sourceRow.modelData.name
                                confirmDelete.open()
                            }
                            QQC2.ToolTip.visible: hovered
                            QQC2.ToolTip.text: "Удалить подписку и её серверы"
                        }
                    }
                }
            }
        }
        QQC2.Label {
            Layout.fillWidth: true
            text: "URL с токеном не сохраняется. Чтобы обновить подписку, вставь ту же ссылку повторно. Изменения вступают в силу сразу, кнопка «Применить» не требуется."
            font.pixelSize: 11
            wrapMode: Text.Wrap
            opacity: 0.65
        }
    }

    QQC2.Dialog {
        id: confirmDelete
        property string sourceId: ""
        property string sourceName: ""
        parent: page
        anchors.centerIn: parent
        modal: true
        title: "Удалить подписку?"
        standardButtons: QQC2.Dialog.Yes | QQC2.Dialog.No
        onAccepted: vpn.removeSubscription(sourceId)
        contentItem: QQC2.Label {
            text: "Все узлы подписки «" + confirmDelete.sourceName + "» будут удалены."
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            width: 300
        }
    }
}
