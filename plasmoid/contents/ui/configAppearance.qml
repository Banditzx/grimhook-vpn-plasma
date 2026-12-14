import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami

Item {
    id: page
    implicitWidth: 470
    implicitHeight: 420
    property alias cfg_showServerList: servers.checked
    property alias cfg_showLatency: latency.checked

    BackendInstaller { id: installer }
    QQC2.ScrollView {
        id: scroll
        anchors.fill: parent
        anchors.margins: Kirigami.Units.largeSpacing * 2
        contentWidth: availableWidth

        Kirigami.FormLayout {
            width: scroll.availableWidth

            QQC2.CheckBox {
                id: servers
                Kirigami.FormData.label: "Основное окно:"
                text: "Показывать список серверов"
            }
            QQC2.CheckBox {
                id: latency
                text: "Показывать задержку подключения"
            }
            QQC2.Label {
                text: "Настройки вида применяются кнопкой «Применить»."
                wrapMode: Text.Wrap
                opacity: 0.65
            }

            QQC2.Label {
                Kirigami.FormData.isSection: true
                text: "О приложении"
                font.bold: true
            }
            QQC2.ToolButton {
                Kirigami.FormData.label: "Разработчик:"
                text: "Banditzx"
                onClicked: Qt.openUrlExternally("https://github.com/Banditzx")
            }
            QQC2.Button {
                text: installer.busy ? "Установка…" : "Обновить системную часть"
                icon.name: "system-software-update"
                enabled: !installer.busy
                onClicked: installer.start(false)
            }
            QQC2.ToolButton {
                text: "Установить системную часть из файла…"
                enabled: !installer.busy
                onClicked: installer.start(true)
            }
            QQC2.Label {
                text: installer.message
                visible: text.length > 0
                wrapMode: Text.Wrap
            }
            QQC2.Label {
                Kirigami.FormData.label: "Лицензия:"
                text: "MIT · свободное ПО"
            }
            QQC2.Label {
                Kirigami.FormData.isSection: true
                text: "Мои проекты"
                font.bold: true
            }
            QQC2.ToolButton {
                text: "TabLink · tablink.by"
                onClicked: Qt.openUrlExternally("https://www.tablink.by")
            }
            QQC2.ToolButton {
                text: "Grimhook VPN · Telegram"
                onClicked: Qt.openUrlExternally("https://t.me/grimhook_vpn_bot")
            }
            QQC2.Label {
                text: "Made in Belarus"
                font.pointSize: Kirigami.Theme.smallFont.pointSize
                opacity: 0.65
            }
        }
    }
}
