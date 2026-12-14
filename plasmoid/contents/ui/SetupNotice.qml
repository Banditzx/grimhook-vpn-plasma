import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

ColumnLayout {
    id: notice
    required property var controller
    BackendInstaller {
        id: installer
        onInstalled: notice.controller.refresh()
    }
    spacing: Kirigami.Units.largeSpacing
    Kirigami.Icon {
        source: "network-vpn"
        Layout.alignment: Qt.AlignHCenter
        Layout.preferredWidth: Kirigami.Units.iconSizes.large
        Layout.preferredHeight: Kirigami.Units.iconSizes.large
    }
    Kirigami.Heading {
        Layout.fillWidth: true
        horizontalAlignment: Text.AlignHCenter
        text: notice.controller.bridgeMissing ? "Установи системную часть" : "Служба недоступна"
        wrapMode: Text.Wrap
        level: 2
    }
    QQC2.Label {
        Layout.fillWidth: true
        text: notice.controller.bridgeMissing ?
              "Виджет установлен. Для этой версии нужна системная часть Grimhook VPN 0.5 или новее. Она устанавливается отдельно и управляет сетью с твоего разрешения." :
              "Системная часть найдена, но служба VPN пока не отвечает. Проверь, что она установлена и запущена."
        wrapMode: Text.Wrap
        opacity: 0.8
    }
    QQC2.Button {
        objectName: "installBackendButton"
        Layout.fillWidth: true
        text: installer.busy ? "Установка…" : "Установить системную часть"
        icon.name: "system-software-install"
        enabled: !installer.busy
        onClicked: installer.start(false)
    }
    QQC2.ToolButton {
        Layout.fillWidth: true
        text: "Установить из файла…"
        enabled: !installer.busy
        onClicked: installer.start(true)
    }
    QQC2.BusyIndicator {
        Layout.alignment: Qt.AlignHCenter
        running: installer.busy
        visible: running
    }
    QQC2.Label {
        Layout.fillWidth: true
        visible: text.length > 0
        text: installer.message
        wrapMode: Text.Wrap
    }
    QQC2.Button {
        Layout.fillWidth: true
        text: "Инструкция по установке"
        icon.name: "help-contents"
        onClicked: Qt.openUrlExternally("https://github.com/Banditzx/grimhook-vpn-plasma#installation")
    }
    QQC2.Button {
        Layout.fillWidth: true
        text: "Повторить проверку"
        icon.name: "view-refresh"
        onClicked: notice.controller.refresh()
    }
    QQC2.Label {
        Layout.fillWidth: true
        text: "Автоустановка: CachyOS / Arch Linux x86_64. Потребуется пароль администратора."
        wrapMode: Text.Wrap
        font.pointSize: Kirigami.Theme.smallFont.pointSize
        opacity: 0.65
    }
}
